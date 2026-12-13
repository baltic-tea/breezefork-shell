#include "test_runner.h"

#include "breeze-js/script.h"
#include "shell/script/binding_qjs.h"
#include "shell/script/binding_types.hpp"

#include <Windows.h>
#include <cstdint>
#include <future>
#include <memory>
#include <type_traits>
#include <string>

SHELL_TEST(caller_window_owner_contract) {
    // 1. nullptr & invalid HWND preserve host_pid and zero hwnd
    auto nilCtx = mb_shell::js::js_menu_context::$from_window(nullptr);
    SHELL_CHECK(nilCtx.window_info.host_pid == GetCurrentProcessId());
    SHELL_CHECK(nilCtx.window_info.hwnd == 0);

    auto badCtx = mb_shell::js::js_menu_context::$from_window(
        reinterpret_cast<void *>(static_cast<uintptr_t>(0xDEADFACEULL)));
    SHELL_CHECK(badCtx.window_info.host_pid == GetCurrentProcessId());
    SHELL_CHECK(badCtx.window_info.hwnd == 0);

    // 2. Real HWND sets valid JS-safe hwnd, host_pid, title, and class_name
    HWND hwnd = CreateWindowExW(
        0, L"STATIC", L"NightOwnerTestTitle", 0, 10, 20, 120, 40,
        HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    SHELL_CHECK(hwnd != nullptr);

    const auto closeOwner = std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)>(hwnd, DestroyWindow);
    auto validCtx = mb_shell::js::js_menu_context::$from_window(hwnd);
    SHELL_CHECK(validCtx.window_info.host_pid == GetCurrentProcessId());
    SHELL_CHECK(validCtx.window_info.hwnd > 0);
    SHELL_CHECK(validCtx.window_info.hwnd <= 9007199254740991LL);
    SHELL_CHECK(static_cast<uintptr_t>(validCtx.window_info.hwnd) ==
                reinterpret_cast<uintptr_t>(hwnd));
    SHELL_CHECK(validCtx.window_info.class_name == "Static");
    SHELL_CHECK(validCtx.window_info.title == "NightOwnerTestTitle");
    SHELL_CHECK(!validCtx.window_info.executable_path.empty());

    // 3. Round-trip through QuickJS bindings
    std::promise<std::pair<int64_t, uint32_t>> jsProm;
    auto jsFut = jsProm.get_future();

    breeze::script_context rt;
    rt.on_bind.push_back([&]() {
        auto &mod = rt.js->addModule("mshell");
        mshell_bindAll(mod);
        mod.function("__night_window_context", [&] { return validCtx; });
        mod.function("__night_report_win",
                     [&](int64_t h, uint32_t p) {
                         jsProm.set_value({h, p});
                     });
    });
    rt.reset_runtime();

    const std::string code =
        "import * as mshell from 'mshell';\n"
        "const w = mshell.__night_window_context().window_info;\n"
        "mshell.__night_report_win(w.hwnd, w.host_pid);\n";
    auto evalRes = rt.eval_string(code, "n3_window.js");
    SHELL_CHECK(evalRes.has_value());
    SHELL_CHECK(jsFut.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    const auto [jsHwnd, jsHostPid] = jsFut.get();
    SHELL_CHECK(jsHwnd == validCtx.window_info.hwnd);
    SHELL_CHECK(jsHostPid == validCtx.window_info.host_pid);

    rt.stop_event_loop_in_time(std::chrono::milliseconds(50));
}
