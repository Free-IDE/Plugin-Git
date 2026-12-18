#include "../review.h"
using namespace source_control;

void Check(bool value) {
    if (!value) throw std::runtime_error("review invariant failed");
}

int main() {
    Graph graph;
    auto merge = graph.Add({{"merge"}, {{"left"}, {"right"}}});
    auto left = graph.Add({{"left"}, {{"base"}}});
    auto right = graph.Add({{"right"}, {{"base"}}});
    auto base = graph.Add({{"base"}});
    Check(merge.parents.size() == 2 && left.node != right.node);
    Check(left.parents.at(0) == base.node && right.parents.at(0) == base.node);
    Check(left.passing.at(0) == right.node && base.parents.empty());

    git::FileDiff patch;
    using enum git::LineKind;
    patch.hunks = {{1, {}, {{1, Deleted, 2, -1, "b\n"}, {2, Added, -1, 2, "B\n"}}},
                   {2, {}, {{3, Context, 4, 4, "d\n"}, {4, Added, -1, 5, "end"}}}};
    Check(Apply("a\nb\nc\nd\n", patch) == "a\nB\nc\nd\nend");
    bool stale = false;
    try { Apply("a\nchanged\nc\nd\n", patch); } catch (const std::runtime_error&) { stale = true; }
    Check(stale);

    git::StatusSnapshot status;
    std::vector<git::RemoteInfo> remotes{{"origin"}, {"upstream"}};
    Check(Destination(status, {}, remotes).updates.empty());
    status.head = {git::HeadKind::Attached, "refs/heads/local", git::ObjectId{"abc"}};
    auto request = Destination(status, "refs/remotes/upstream/team/topic", remotes);
    Check(request.remote == "upstream" && request.updates.at(0).destination == "refs/heads/team/topic");
    Check(request.updates[0].policy == git::PushPolicy::Normal && request.updates[0].source == status.head.target);
    Check(Destination(status, "refs/remotes/unknown/main", remotes).updates.empty());
    status.head.kind = git::HeadKind::Detached;
    Check(Destination(status, {}, remotes).updates.empty());
}
