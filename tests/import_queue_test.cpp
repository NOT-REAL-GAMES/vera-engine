#include "core/import_queue.hpp"
#include <iostream>
#include <stdexcept>

using namespace engine::core;

void check(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}

int main() try {
    ImportQueue q;
    const auto original = q.current();
    auto &village = q.enqueue({"village.glb", ImportAction::Open});
    auto &tree = q.enqueue({"tree.vera"});
    auto &car = q.enqueue({"car.glb"});
    auto &deleted = q.enqueue({"house.glb"});
    auto &independent = q.enqueue({"library.glb", ImportAction::Library});
    check(q.start() == &village && !q.start(), "expected a single active job");
    check(q.cancel(deleted) && q.active() == &village, "cancelling a waiting job affected the worker");
    auto first = village.attempt;
    check(q.finish(first, false, "bad texture"), "failed open");
    check(tree.held(q.current()) && car.held(q.current()) && q.current() == original, "dependent jobs were released");
    check(q.start() == &independent && q.finish(independent.attempt, true, "stored"), "independent job stalled");
    check(!q.start(), "an addition ran against the wrong scene");
    auto &other = q.enqueue({"village.glb", ImportAction::Open});
    check(other.destination != village.destination, "file name reused a destination");
    check(q.start() == &other && q.finish(other.attempt, true, "ready"), "independent open");
    check(!q.start(), "same-name open released the original additions");
    check(q.retry(village) && q.start() == &village && village.attempt != first, "retry identity");
    check(!q.finish(first, true, "late") && q.current() == other.destination, "late worker was accepted");
    check(q.finish(village.attempt, true, "ready") && q.current() == village.destination, "retry acceptance");
    check(q.start() == &tree && q.finish(tree.attempt, true, "ready"), "tree FIFO");
    check(q.start() == &car && q.finish(car.attempt, true, "ready"), "car FIFO");
    check(!q.start(), "addition published twice");
    auto &cancelled = q.enqueue({"city.glb", ImportAction::Open});
    auto &lamp = q.enqueue({"lamp.glb"});
    check(q.start() == &cancelled && q.cancel(cancelled), "cancel during preview");
    check(!q.finish(cancelled.attempt, true, "late") && !q.start(), "cancelled job reappeared");
    check(q.redirect(lamp) && q.start() == &lamp && q.finish(lamp.attempt, true, "ready"), "redirect failed");
    auto &target = q.enqueue({"tree.vera", ImportAction::Add, 42, 17});
    q.newScene();
    check(!q.start() && q.redirect(target) && !target.target && !target.placement, "old target reused across scenes");
    check(q.start() == &target && q.cancel(target), "redirected target did not run");
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
