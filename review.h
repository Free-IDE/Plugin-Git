#pragma once
#include <huxerui/git.h>
#include <algorithm>
#include <stdexcept>

namespace source_control {
namespace git = huxerui::git;

struct GraphRow {
    size_t node;
    bool incoming;
    std::vector<size_t> passing, parents;
};

// An occupied column points to the next commit expected on that lane.
// Reuse an existing lane when two branches share an ancestor.
class Graph {
    std::vector<std::string> lanes;
    size_t Slot(const std::string& id) {
        auto found = std::ranges::find(lanes, id);
        if (found != lanes.end()) return found - lanes.begin();
        auto empty = std::ranges::find(lanes, "");
        if (empty == lanes.end()) {
            lanes.push_back(id);
            return lanes.size() - 1;
        }
        *empty = id;
        return empty - lanes.begin();
    }
public:
    GraphRow Add(const git::CommitSummary& commit) {
        bool incoming = std::ranges::find(lanes, commit.id.hex) != lanes.end();
        GraphRow row{Slot(commit.id.hex), incoming};
        lanes[row.node].clear();
        for (size_t i = 0; i < lanes.size(); ++i)
            if (!lanes[i].empty()) row.passing.push_back(i);
        for (const auto& parent : commit.parents) row.parents.push_back(Slot(parent.hex));
        return row;
    }
};

// Rebuild the worktree side from the library's reviewed patch. This avoids
// reopening a mutable path and accidentally reading a symlink or a newer edit.
inline std::string Apply(const std::string& original, const git::FileDiff& patch) {
    std::string text;
    size_t pos = 0;
    int number = 1;
    auto consume = [&]() {
        if (pos >= original.size()) throw std::runtime_error("Invalid Git patch");
        auto end = original.find('\n', pos);
        auto start = pos;
        pos = end == std::string::npos ? original.size() : end + 1;
        ++number;
        return std::string_view(original).substr(start, pos - start);
    };
    for (const auto& hunk : patch.hunks) {
        for (const auto& line : hunk.lines) {
            if (line.kind == git::LineKind::Marker) continue;
            if (line.kind != git::LineKind::Added) {
                while (number < line.old_line) text += consume();
                if (number != line.old_line || consume() != line.text)
                    throw std::runtime_error("Git index changed. Refresh and retry.");
            }
            if (line.kind != git::LineKind::Deleted) text += line.text;
        }
    }
    text.append(original, pos);
    return text;
}

inline std::string Branch(std::string ref) {
    if (ref.starts_with("refs/heads/")) ref.erase(0, 11);
    return ref;
}

inline git::PushRequest Destination(const git::StatusSnapshot& status, const std::optional<std::string>& upstream,
                                    const std::vector<git::RemoteInfo>& remotes) {
    git::PushRequest request;
    if (status.head.kind != git::HeadKind::Attached || !status.head.target) return request;
    size_t longest = 0;
    for (const auto& remote : remotes) {
        const auto prefix = "refs/remotes/" + remote.name + "/";
        if (upstream ? !upstream->starts_with(prefix) : (remote.name != "origin" && remotes.size() != 1)) continue;
        if (prefix.size() <= longest) continue;
        longest = prefix.size();
        request.updates.clear();
        request.remote = remote.name;
        request.updates.push_back({status.head.target, upstream ? "refs/heads/" + upstream->substr(prefix.size())
                                                                : status.head.reference});
    }
    return request;
}
} // namespace source_control
