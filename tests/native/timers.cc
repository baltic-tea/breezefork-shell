#include "test_runner.h"

#include "breeze-js/script.h"
#include "shell/script/binding_qjs.h"
#include "shell/script/timer_internal.h"

#include <atomic>
#include <chrono>
#include <future>
#include <vector>

SHELL_TEST(timer_schedule_artificial_clock_and_cancel) {
    mb_shell::detail::timer_schedule sched;
    SHELL_CHECK(!sched.next_deadline_ms().has_value());

    const int64_t t0 = 1000;
    const int id6000 = sched.add(t0, 6000, false, 1);
    SHELL_CHECK(sched.next_deadline_ms() == t0 + 6000);

    // Earlier timer updates next deadline immediately without polling.
    const int id100 = sched.add(t0, 100, false, 1);
    const int id45 = sched.add(t0, 45, false, 1);
    const int id30a = sched.add(t0, 30, false, 1);
    const int id30b = sched.add(t0, 30, false, 1);
    const int id25 = sched.add(t0, 25, false, 1);
    const int id0 = sched.add(t0, 0, false, 1);
    SHELL_CHECK(sched.next_deadline_ms() == t0);

    std::vector<int> fired;
    for (int64_t now : {t0, t0 + 25, t0 + 30, t0 + 45, t0 + 100}) {
        while (auto due = sched.pop_due(now)) {
            fired.push_back(due->id);
            sched.finish_dispatch(due->id, now);
        }
    }
    SHELL_CHECK((fired == std::vector<int>{id0, id25, id30a, id30b, id45, id100}));
    SHELL_CHECK(sched.next_deadline_ms() == t0 + 6000);

    // Generation invalidation clears the stale 6000ms timer.
    SHELL_CHECK(sched.invalidate_generation(1) == 1);
    SHELL_CHECK(sched.empty());
    SHELL_CHECK(!sched.contains(id6000));
    SHELL_CHECK(!sched.next_deadline_ms().has_value());

    // Repeat timer after a 60s jump fires once and schedules from wake time (no burst).
    const int rep = sched.add(t0, 50, true, 2);
    const int64_t afterSleep = t0 + 60000;
    auto due = sched.pop_due(afterSleep);
    SHELL_CHECK(due.has_value() && due->id == rep);
    SHELL_CHECK(!sched.pop_due(afterSleep).has_value());
    SHELL_CHECK(sched.finish_dispatch(rep, afterSleep));
    SHELL_CHECK(sched.next_deadline_ms() == afterSleep + 50);

    // Cancelling inside callback stops rescheduling.
    auto due2 = sched.pop_due(afterSleep + 50);
    SHELL_CHECK(due2.has_value() && due2->id == rep);
    SHELL_CHECK(sched.cancel(rep));
    SHELL_CHECK(!sched.finish_dispatch(rep, afterSleep + 50));
    SHELL_CHECK(sched.empty());
}

SHELL_TEST(timers_dispatch_on_js_thread_and_respect_cancellation) {
    std::promise<std::string> report;
    auto result = report.get_future();
    breeze::script_context script;
    script.on_bind.push_back([&] {
        auto &module = script.js->addModule("mshell");
        mshell_bindAll(module);
        module.function("__report_timers", [&](std::string value) {
            report.set_value(std::move(value));
        });
    });
    script.reset_runtime();

    auto loaded = script.eval_string(
        "import {infra, __report_timers} from 'mshell';"
        "const order = [];"
        "const cancelled = infra.setTimeout(() => order.push('cancelled'), 6000);"
        "infra.clearTimeout(cancelled);"
        "let repeat = 0;"
        "const id = infra.setInterval(() => {"
        "  if (++repeat === 2) infra.clearInterval(id);"
        "}, 10);"
        "for (const ms of [100, 45, 30, 25, 0]) "
        "  infra.setTimeout(() => order.push(ms), ms);"
        "order.push('sync');"
        "infra.setTimeout(() => __report_timers(order.join(',') + ':' + repeat), 300);",
        "night-timers.js");
    SHELL_CHECK(loaded.has_value());
    SHELL_CHECK(result.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    SHELL_CHECK(result.get() == "sync,0,25,30,45,100:2");

    // Stale generation timers must be dropped after runtime reset while new generation fires.
    std::atomic_int gen1Calls{0};
    std::promise<int> gen2Done;
    auto gen2Fut = gen2Done.get_future();
    script.on_bind.clear();
    script.on_bind.push_back([&] {
        auto &module = script.js->addModule("mshell");
        mshell_bindAll(module);
        module.function("__gen1_tick", [&] { gen1Calls.fetch_add(1); });
        module.function("__gen2_tick", [&] { gen2Done.set_value(1); });
    });
    script.reset_runtime();
    SHELL_CHECK(script.eval_string(
        "import {infra, __gen1_tick} from 'mshell';"
        "infra.setTimeout(() => __gen1_tick(), 40);",
        "gen1.js").has_value());
    script.stop_event_loop_in_time(std::chrono::milliseconds(50));
    script.reset_runtime();
    SHELL_CHECK(script.eval_string(
        "import {infra, __gen2_tick} from 'mshell';"
        "infra.setTimeout(() => __gen2_tick(), 80);",
        "gen2.js").has_value());
    SHELL_CHECK(gen2Fut.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    SHELL_CHECK(gen2Fut.get() == 1);
    SHELL_CHECK(gen1Calls.load() == 0);
    script.stop_event_loop_in_time(std::chrono::milliseconds(500));
}
