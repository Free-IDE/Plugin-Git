#pragma once
#include "review.h"
#include <freeide_side_panel.h>
#include <freeide_project.h>
#include <huxerui/huxerui.h>
#include <filesystem>
#include <map>

namespace source_control {
using namespace huxerui;
using freeide::plugins::DiffViewer;

template<class T> T Require(git::GitResult<T> result) {
    if (!result.Succeeded()) throw std::runtime_error(result.Error().message);
    return std::move(result.Value());
}

inline void Check(const git::WriteReport& report) {
    if (!report.Succeeded())
        throw std::runtime_error(report.issue ? report.issue->message : "Git operation incomplete");
}

using Push = git::Transfer<git::PushOutcome>;
struct Session {
    File directory;
    git::GitService service;
    std::optional<git::Repository> repo;
    git::StatusSnapshot status;
    git::PushRequest push;
    std::string endpoint, tracking;
    std::optional<Push> transfer;
    std::optional<git::AuthChallenge> challenge;
    bool needsIdentity = false;
    bool busy = false, confirming = false, error = false;
    std::string notice;

    std::optional<git::HistoryCursor> history;
    bool end = false;
    std::vector<git::CommitSummary> commits;
    std::map<std::string, std::string> refs;
    std::optional<git::ObjectId> selected;
    std::vector<git::FileDelta> files;
    size_t visible = 100;

    explicit Session(File project) : directory(std::move(project)) {}
    ~Session() { if (transfer) transfer->RequestStop(); }

    Task<void> More() {
        auto page = Require(co_await history->NextAsync(40));
        end = page.exhausted;
        commits.insert(commits.end(), page.commits.begin(), page.commits.end());
    }

    Task<void> Refresh() {
        confirming = false;
        push.updates.clear();
        selected.reset();
        reviewedPath.clear();
        commits.clear();
        refs.clear();
        history.reset();
        tracking.clear();
        repo.reset();
        auto location = Require(co_await service.DiscoverAsync(directory));
        if (!location.work_directory) throw std::runtime_error("Bare repository");
        auto opened = Require(co_await service.OpenAsync(location));
        status = Require(co_await opened.StatusAsync());
        repo = opened;
        needsIdentity = !Require(co_await repo->ReadIdentityAsync());
        auto info = Require(co_await repo->InspectAsync());
        auto remotes = Require(co_await repo->ListRemotesAsync());
        push = Destination(status, info.upstream, remotes);
        for (const auto& remote : remotes)
            if (remote.name == push.remote) endpoint = remote.push_url.empty() ? remote.fetch_url : remote.push_url;
        for (auto& ref : Require(co_await repo->ListRefsAsync())) {
            if (!ref.target || !ref.symbolic_target.empty()) continue;
            if (ref.name == info.upstream && status.head.target) {
                auto counts = co_await repo->CompareReachabilityAsync(*status.head.target, *ref.target);
                if (counts.Succeeded())
                    tracking = "  ↑" + std::to_string(counts->ahead) + " ↓" + std::to_string(counts->behind);
            }
            auto name = Branch(ref.name);
            if (name.starts_with("refs/remotes/")) name.erase(0, 13);
            if (name.starts_with("refs/tags/")) name.erase(0, 10);
            auto& labels = refs[ref.peeled.value_or(*ref.target).hex];
            if (!labels.empty()) labels += " · ";
            labels += name;
        }
        git::HistoryQuery query;
        query.all_refs = true;
        history.emplace(Require(co_await repo->OpenHistoryAsync(query)));
        co_await More();
    }

    std::string reviewedPath;
    git::DiffKind reviewedKind = git::DiffKind::Worktree;

    Task<void> Inspect(git::ObjectId id, DiffViewer viewer) {
        git::DiffQuery query;
        query.kind = git::DiffKind::Commit;
        query.commit = id;
        files = Require(co_await repo->SummarizeDiffAsync(query)).files;
        selected = id;
        reviewedPath.clear();
        // Some binary deltas are only classified when Lib-Git reads their patch.
        for (const auto& file : files) {
            if (file.binary) continue;
            const auto& path = file.new_path.empty() ? file.old_path : file.new_path;
            if (co_await Diff(viewer, path, git::DiffKind::Commit, true)) co_return;
        }
        if (!files.empty()) throw std::runtime_error("No previewable text changes");
    }

    Task<std::string> Blob(std::optional<git::ObjectId> id) {
        if (!id) co_return std::string{};
        auto bytes = Require(co_await repo->ReadBlobAsync(*id, 2 * 1024 * 1024));
        co_return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    Task<bool> Diff(DiffViewer viewer, std::string path, git::DiffKind kind, bool skipUnsupported) {
        if (!viewer.open) throw std::runtime_error("Update FreeIDE for CodeEdit diff support");
        git::PatchQuery query;
        query.path = path;
        query.comparison.kind = kind;
        if (kind == git::DiffKind::Commit) query.comparison.commit = selected;
        auto patch = Require(co_await repo->ReadPatchAsync(query));
        if (patch.file.binary || patch.truncated) {
            if (skipUnsupported) co_return false;
            throw std::runtime_error("Binary or oversized diff");
        }
        auto before = co_await Blob(patch.file.old_id);
        std::string after, title;
        if (kind == git::DiffKind::Worktree) {
            after = Apply(before, patch);
            title = "Index → Worktree";
        } else {
            after = co_await Blob(patch.file.new_id);
            title = kind == git::DiffKind::Commit ? selected->hex.substr(0, 8) : "HEAD → Index";
        }
        if (before.find('\0') != std::string::npos || after.find('\0') != std::string::npos) {
            if (skipUnsupported) co_return false;
            throw std::runtime_error("Binary file");
        }
        (*viewer.open)(path, path + "    " + title, std::move(before), std::move(after));
        reviewedPath = path;
        reviewedKind = kind;
        co_return true;
    }

    Task<void> Review(DiffViewer viewer, std::string path, git::DiffKind kind) {
        co_await Diff(viewer, std::move(path), kind, false);
    }

    Task<void> Stage(std::string path, bool undo) {
        std::vector<std::string> paths{std::move(path)};
        if (undo) Check((co_await repo->UnstageFilesAsync(paths)).report);
        else Check((co_await repo->StageFilesAsync(paths)).report);
        co_await Refresh();
    }

    Task<void> Commit(State<TextEditingValue> message, std::string name, std::string email) {
        git::CommitRequest request;
        if (needsIdentity) request.author = request.committer = git::Signature{name, email};
        request.expected = status.commit;
        request.message = message->text;
        auto outcome = co_await repo->CommitAsync(request);
        Check(outcome.report);
        message = TextEditingValue{};
        if (outcome.created_commit) notice = "✓ " + outcome.created_commit->hex.substr(0, 8);
        co_await Refresh();
    }

    Task<void> Send(TaskScope scope, State<int> revision) {
        confirming = false;
        if (!status.head.target || push.updates.empty() || !push.updates.front().source)
            throw std::runtime_error("No branch to push");
        auto current = Require(co_await repo->InspectAsync());
        if (current.head != status.head) throw std::runtime_error("HEAD changed. Refresh first.");
        auto remotes = Require(co_await repo->ListRemotesAsync());
        auto remote = std::ranges::find(remotes, push.remote, &git::RemoteInfo::name);
        if (remote == remotes.end() || (remote->push_url.empty() ? remote->fetch_url : remote->push_url) != endpoint)
            throw std::runtime_error("Remote changed. Refresh first.");
        transfer.emplace(Require(service.StartPush(*repo, push)));
        revision = revision.Get() + 1;
        auto observer = transfer->Observe(scope, [this, revision](git::TransferSnapshot progress) {
            challenge = progress.authentication;
            if (challenge && (!challenge->endpoint.starts_with("https://") ||
                              !(challenge->allowed & static_cast<unsigned>(git::CredentialKind::UserPassword)))) {
                (void)transfer->AnswerAuth(challenge->id, std::nullopt);
                challenge.reset();
            }
            revision = revision.Get() + 1;
        });
        auto result = co_await transfer->WaitAsync();
        transfer.reset();
        challenge.reset();
        if (!result.report.Succeeded()) {
            const auto issue = result.report.issue;
            if (issue && (issue->code == git::ErrorCode::NonFastForward || issue->libgit2_code == -11))
                throw std::runtime_error("Push rejected. Integrate upstream changes first.");
            throw std::runtime_error("Push failed. Check remote and branch. " +
                                     (issue ? issue->message : std::string{}));
        }
        for (auto& ref : result.references)
            if (ref.status != git::RefPushStatus::Updated && ref.status != git::RefPushStatus::UpToDate)
                throw std::runtime_error("Push rejected " + ref.diagnostic);
        notice = "✓ " + push.remote + "/" + Branch(push.updates.front().destination);
        co_await Refresh();
    }
};
} // namespace source_control
