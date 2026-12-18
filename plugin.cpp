#include "session.h"
#include <utility>
#include <huxerui/pluginkit/plugin.h>

namespace source_control {

VectorAsset RefreshIcon(Color color) {
    return VectorAsset::Create({20.0F, 20.0F}, [color](VectorBuilder& builder) {
        Path ring;
        ring.MoveTo({15.0F, 7.0F}).QuadraticTo({10.0F, 2.0F}, {5.0F, 6.0F})
            .QuadraticTo({1.0F, 10.0F}, {5.0F, 15.0F})
            .QuadraticTo({10.0F, 19.0F}, {15.0F, 14.0F});
        builder.StrokePath(std::move(ring), color, StrokeStyle{.width = 1.8F, .cap = StrokeCap::Round,
                                                               .join = StrokeJoin::Round});
        Path arrow;
        arrow.MoveTo({10.5F, 7.0F}).LineTo({15.0F, 7.0F}).LineTo({15.0F, 2.5F});
        builder.StrokePath(std::move(arrow), color, StrokeStyle{.width = 1.8F, .cap = StrokeCap::Round,
                                                                .join = StrokeJoin::Round});
    });
}

VectorAsset PushIcon(Color color) {
    return VectorAsset::Create({20.0F, 20.0F}, [color](VectorBuilder& builder) {
        Path arrow;
        arrow.MoveTo({10.0F, 13.0F}).LineTo({10.0F, 3.0F});
        builder.StrokePath(std::move(arrow), color, StrokeStyle{.width = 1.8F, .cap = StrokeCap::Round});
        Path head;
        head.MoveTo({6.0F, 7.0F}).LineTo({10.0F, 3.0F}).LineTo({14.0F, 7.0F});
        builder.StrokePath(std::move(head), color, StrokeStyle{.width = 1.8F, .cap = StrokeCap::Round,
                                                              .join = StrokeJoin::Round});
        Path tray;
        tray.MoveTo({4.0F, 12.0F}).LineTo({4.0F, 16.0F}).LineTo({16.0F, 16.0F}).LineTo({16.0F, 12.0F});
        builder.StrokePath(std::move(tray), color, StrokeStyle{.width = 1.8F, .cap = StrokeCap::Round,
                                                              .join = StrokeJoin::Round});
    });
}

View GraphCell(GraphRow row, size_t width, const ThemeSpec& theme) {
    const bool dark = theme.brightness == ThemeBrightness::Dark;
    const Color palette[] = {theme.colors.primary, dark ? Color::Rgb(75,205,160) : Color::Rgb(14,126,100),
        dark ? Color::Rgb(241,177,96) : Color::Rgb(173,87,19), theme.colors.error};
    const float step = std::min(11.f, 50.f / width);
    return Canvas([row, palette, step](PaintContext& ctx, Size size) {
        auto x = [step](size_t n) { return 7.f + n * step; };
        auto line = [&](Point a, Point b, size_t lane) {
            ctx.DrawLine(a, b, palette[lane % 4], StrokeStyle{.width=1.7f});
        };
        const Point center{x(row.node), size.height / 2};
        for (auto n : row.passing) line({x(n), 0}, {x(n), size.height}, n);
        if (row.incoming) line({center.x, 0}, center, row.node);
        for (auto n : row.parents) line(center, {x(n), size.height}, n);
        ctx.DrawCircle(center, 3.7f, palette[row.node % 4]);
    }).With(Frame{.width=14.f + (width-1)*step});
}

View Panel(File directory, std::string requested) {
    auto state = UseState(std::shared_ptr<Session>{});
    if (!state.Get()) state = std::make_shared<Session>(directory);
    const auto s = state.Get();
    const auto revision = UseState(0);
    (void)revision.Get();
    const auto update = [revision] { revision = revision.Get() + 1; };
    const auto tasks = UseTaskScope();
    using freeide::plugins::PanelNotifications;
    const auto notifications = UseEnvironment<PanelNotifications>();
    const auto viewer = UseEnvironment<DiffViewer>();
    const auto message = UseState(TextEditingValue{});
    const auto author = UseState(TextEditingValue{});
    const auto email = UseState(TextEditingValue{});
    const auto user = UseState(TextEditingValue{});
    const auto token = UseState(TextEditingValue{});
    const auto showGraph = UseState(false);
    const auto& theme = UseTheme();
    const auto colors = theme.colors;
    const bool zh = UseEnvironment<Locale>().LanguageTag().starts_with("zh");
    const auto tr = [zh](const char* cn, const char* en) { return std::string(zh ? cn : en); };
    const auto report = [s, notifications](std::string text, bool error) {
        if (error) text = s->directory.Name() + ": " + text;
        if (notifications.show) {
            (*notifications.show)(error ? PanelNotifications::Tone::Error : PanelNotifications::Tone::Success,
                                  std::move(text));
        } else {
            // Older hosts only support inline feedback.
            s->notice = std::move(text);
            s->error = error;
        }
    };
    const auto run = [=](Task<void> job) {
        if (s->busy) return;
        s->busy = true;
        s->notice.clear();
        s->error = false;
        update();
        tasks.Launch([s, update, report, job=std::move(job)]() mutable -> Task<void> {
            try {
                co_await std::move(job);
                if (!s->notice.empty()) report(std::exchange(s->notice, {}), false);
            } catch (const std::exception& e) {
                report(e.what(), true);
            }
            s->busy = false;
            update();
        });
    };
    Lifecycle([=] {
        run(s->Refresh());
        return [s] { if (s->transfer) s->transfer->RequestStop(); };
    });
    auto label = [&](std::string value, bool muted=false) {
        return Text(value, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis)
            .With(Foreground(muted ? colors.on_surface_variant : colors.on_surface), Tooltip(value));
    };
    auto action = [&](std::string title, auto click, bool enabled=true, bool active=false) {
        return Button(title).OnClick(click).With(Enabled(enabled),
            Background(active ? colors.primary_container : colors.surface_container_high));
    };
    auto field = [&](State<TextEditingValue> value, std::string hint, bool secure=false) {
        return TextField(value).Placeholder(hint).Label(hint).Secure(secure)
            .Variant(TextFieldVariant::Outlined).OnChanged([value](const TextEditingValue& v) { value = v; });
    };
    Views top;
    const bool idle = !s->busy;
    const auto branch = s->repo ? Branch(s->status.head.reference) : directory.Name();
    top.Add(Row{
        label(branch + s->tracking).With(Grow()),
        IconButton(RefreshIcon(theme.colors.on_surface_variant), tr("刷新", "Refresh"))
            .OnClick([=]{ run(s->Refresh()); })
            .With(Enabled(idle), Tooltip(tr("刷新", "Refresh")), Frame{.width = 32.0F, .height = 32.0F}),
        IconButton(PushIcon(theme.colors.on_surface_variant), tr("推送", "Push"))
            .OnClick([=]{ s->confirming = true; update(); })
            .With(Enabled(idle && !s->push.updates.empty() && !s->confirming),
                  Tooltip(tr("推送", "Push")), Frame{.width = 32.0F, .height = 32.0F}),
    }.With(Spacing(4.f), CrossAlign(CrossAxisAlignment::Center)));
    if (!s->notice.empty()) top.Add(Text(s->notice, TextRole::Label).LineLimit(4).Overflow(TextOverflow::Ellipsis)
        .With(Foreground(s->error ? colors.error : colors.primary), Tooltip(s->notice)));
    if (s->busy) top.Add(ProgressBar());
    if (s->confirming) {
        top.Add(Text(s->push.updates[0].source->hex.substr(0,8) + " → " + s->push.remote + "/" +
                     Branch(s->push.updates[0].destination), TextRole::Label));
        top.Add(Text(s->endpoint, TextRole::Label));
        top.Add(Row{
            action(tr("确认推送","Push now"), [=]{ run(s->Send(tasks, revision)); }, idle, true),
            action(tr("取消","Cancel"), [=]{ s->confirming = false; update(); }),
        }.With(Spacing(6.f)));
    }
    if (s->challenge && s->transfer) {
        top.Add(Text(s->challenge->endpoint, TextRole::Label));
        top.Add(field(user, tr("用户名","Username")));
        top.Add(field(token, tr("访问令牌","Access token"), true));
        top.Add(action(tr("本次使用","Use once"), [=] {
            if (s->challenge && s->transfer) {
                git::Credential answer{git::CredentialKind::UserPassword, user->text, token->text};
                token = TextEditingValue{};
                auto result = s->transfer->AnswerAuth(s->challenge->id, std::move(answer));
                if (!result.Succeeded()) {
                    report(result.Error().message, true);
                    update();
                }
            }
        }, !token->text.empty()));
    }
    if (s->transfer)
        top.Add(action(tr("停止推送","Stop push"), [=] { if (s->transfer) s->transfer->RequestStop(); token = TextEditingValue{}; }));
    Views items;
    const auto fileRow = [&](std::string path, git::DiffKind kind, std::string badge, bool conflict=false) {
        bool staged = kind == git::DiffKind::Staged;
        auto file = std::filesystem::path(path);
        const bool selected = s->reviewedPath.empty() ? (!requested.empty() && path == requested)
                                                       : (s->reviewedKind == kind && s->reviewedPath == path);
        auto name = file.filename().string();
        if (file.has_parent_path()) name += "   " + file.parent_path().string();
        auto tint = badge == "D" || conflict ? colors.error : colors.primary;
        auto review = Row{Text(badge, TextRole::Label).With(Foreground(tint), Frame{.width=16.f}),
                          label(name).With(Grow())}
            .OnClick([=]{ run(s->Review(viewer, path, kind)); })
            .With(Grow(), Frame{.min_height=28.f}, Focusable{}, Enabled(idle), Tooltip(path),
                  CrossAlign(CrossAxisAlignment::Center), theme.interactions.indication,
                  PointerCursor(PointerCursorKind::Hand), Semantics{.role=SemanticRole::Button, .label=path});
        auto key = std::to_string(int(kind)) + path;
        return Row{review, kind == git::DiffKind::Commit ? View{} :
            action(staged ? "−" : "+", [=]{ run(s->Stage(path, staged)); }, idle && !conflict)
                .With(Tooltip(staged ? tr("取消暂存","Unstage") : tr("暂存","Stage")))}
            .With(Spacing(4.f), Padding(EdgeInsets::Symmetric(4.f,1.f)), CrossAlign(CrossAxisAlignment::Center),
                  Background(selected ? colors.primary_container : Color::Transparent()),
                  CornerRadius(4.f)).Key(key);
    };
    if (s->repo) {
        top.Add(Row{
            action(tr("更改","Changes") + "  " + std::to_string(s->status.files.size()),
                   [=]{ showGraph = false; }, idle, !showGraph.Get()).With(Grow()),
            action(tr("提交图","Graph"), [=]{ showGraph = true; }, idle, showGraph.Get()).With(Grow())
        }.With(Spacing(4.f)));
        if (!showGraph.Get()) {
            const auto staged = std::ranges::count_if(s->status.files, &git::FileStatus::staged);
            const bool valid = message->text.find_first_not_of(" \t\r\n") != std::string::npos;
            bool identified = !s->needsIdentity;
            if (s->needsIdentity && staged) {
                top.Add(field(author, tr("本次提交姓名", "Author name")));
                top.Add(field(email, tr("本次提交邮箱", "Author email")));
                identified = !author->text.empty() && !email->text.empty();
            }
            top.Add(field(message, tr("提交说明","Commit message")).With(Enabled(idle)).Key("commit-message"));
            top.Add(action(tr("提交暂存更改","Commit staged") + "  (" + std::to_string(staged) + ")",
                [=]{ run(s->Commit(message, author->text, email->text)); }, identified && idle && staged && valid && !message->composition, true));
            if (s->status.files.empty()) items.Add(label(tr("工作区干净","Working tree clean"), true));
            for (bool index : {true,false}) {
                size_t shown = 0;
                for (const auto& f : s->status.files) {
                    if (index ? !f.staged : !(f.unstaged || f.untracked || f.conflicted)) continue;
                    if (++shown == 1) items.Add(label(index ? tr("已暂存","Staged") : tr("工作区","Worktree"),true)
                        .With(Padding(EdgeInsets::Symmetric(4.f,6.f))));
                    if (shown > s->visible) break;
                    items.Add(fileRow(f.path, index ? git::DiffKind::Staged : git::DiffKind::Worktree,
                        f.conflicted ? "!" : f.untracked ? "U" : f.deleted ? "D" : "M", f.conflicted));
                }
                if (shown > s->visible)
                    items.Add(action(tr("更多","More"), [=]{ s->visible += 100; update(); }));
            }
        } else if (s->selected) {
            top.Add(action("‹  " + s->selected->hex.substr(0,8), [=]{ s->selected.reset(); update(); },idle));
            if (s->files.empty()) items.Add(label(tr("无文件更改","No file changes"),true));
            for (auto& f : s->files)
                items.Add(fileRow(f.new_path.empty() ? f.old_path : f.new_path, git::DiffKind::Commit,
                    f.kind == git::DeltaKind::Added ? "A" : f.kind == git::DeltaKind::Deleted ? "D" : "M"));
        } else {
            Graph graph;
            std::vector<GraphRow> rows;
            size_t columns = 1;
            for (const auto& c : s->commits) {
                rows.push_back(graph.Add(c));
                columns = std::max(columns, rows.back().node + 1);
                for (auto n : rows.back().parents) columns = std::max(columns, n + 1);
            }
            size_t i = 0;
            for (const auto& commit : s->commits) {
                auto id = commit.id;
                auto ref = s->refs.find(id.hex);
                auto subtitle = id.hex.substr(0,7) + " · " + commit.author.name;
                if (ref != s->refs.end()) subtitle = ref->second + " · " + subtitle;
                items.Add(Row{
                    GraphCell(rows[i++],columns,theme),
                    Column{label(commit.subject), label(subtitle,true)}.With(Grow(), Padding(EdgeInsets::Symmetric(2.f,4.f)),
                        CrossAlign(CrossAxisAlignment::Stretch))
                }.OnClick([=]{ run(s->Inspect(id, viewer)); })
                    .With(Focusable{}, Enabled(idle), CrossAlign(CrossAxisAlignment::Stretch),
                          theme.interactions.indication, PointerCursor(PointerCursorKind::Hand),
                          Semantics{.role=SemanticRole::Button, .label=commit.subject}).Key(id.hex));
            }
            if (s->commits.empty()) items.Add(label(tr("暂无提交","No commits"),true));
            if (s->history && !s->end) items.Add(action(tr("加载更多","Load more"),[=]{ run(s->More()); },idle));
        }
    }
    auto buttons = UseEnvironment<ButtonStyle>();
    buttons.minimum_height = 27;
    buttons.padding = EdgeInsets::Symmetric(8,3);
    buttons.corner_radii = CornerRadii{4.f};
    auto fields = UseEnvironment<TextFieldStyle>();
    fields.show_label = false;
    fields.outlined.minimum_height = 32;
    fields.padding = EdgeInsets::Symmetric(7,4);
    fields.text_style.font = fields.placeholder_style.font = Font::System(theme.typography.label_large);
    return ProvideEnvironment(buttons, ProvideEnvironment(fields, Column{
        Column{std::move(top)}.With(Spacing(6.f), CrossAlign(CrossAxisAlignment::Stretch)),
        Divider(),
        ScrollView(Column{std::move(items)}.With(CrossAlign(CrossAxisAlignment::Stretch)))
            .With(Grow(), ScrollBar()).Key(!showGraph.Get() ? "changes" : s->selected ? "files" : "graph"),
    }.With(Padding(8.f), Spacing(7.f), CrossAlign(CrossAxisAlignment::Stretch))));
}

class GitPanel final : public freeide::plugins::SidePanel {
public:
    View Content() override {
        return Scope([]() -> View {
            auto project = UseEnvironment<freeide::plugins::ProjectContext>();
            auto request = UseEnvironment<freeide::plugins::PanelFileContext>();
            if (!project.local_directory) return Text(UseEnvironment<Locale>().LanguageTag().starts_with("zh")
                ? "请打开本地 Git 项目" : "Open a local Git project", TextRole::Label).With(Padding(10.f));
            return Scope([project,request]{ return Panel(*project.local_directory, request.relative_path); })
                .Key(project.id + project.local_directory->Path());
        });
    }
};
} // namespace source_control

HPK_EXPORT_PLUGIN(nullptr, nullptr,
    huxerui::pluginkit::BindExtension<freeide::plugins::SidePanel, source_control::GitPanel>(
        freeide::plugins::SidePanels))
