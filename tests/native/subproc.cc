#include "test_runner.h"

#include "breeze-js/script.h"
#include "shell/script/binding_qjs.h"
#include "shell/script/binding_types.hpp"
#include "shell/script/subproc_internal.h"
#include "shell/utils.h"

#include <Windows.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <string>
#include <thread>

namespace {
std::string test_child_exe() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::filesystem::path self(std::wstring(buf, n));
    return mb_shell::wstring_to_utf8(
        (self.parent_path() / L"shell_test_child.exe").wstring());
}

std::string temp_dir_utf8(const wchar_t *suffix) {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::filesystem::path p =
        std::filesystem::path(tmp) /
        (std::wstring(L"breeze_shell_n1_") +
         std::to_wstring(GetCurrentProcessId()) + L"_" + suffix);
    return mb_shell::wstring_to_utf8(p.wstring());
}
}  // namespace

SHELL_TEST(subproc_exit_codes_and_streams) {
    const std::string child = test_child_exe();

    auto r0 = mb_shell::js::subproc::run("\"" + child + "\" exit_zero");
    SHELL_CHECK(r0.code == 0);
    SHELL_CHECK(r0.out == "ok\n");
    SHELL_CHECK(r0.err.empty());

    auto r42 = mb_shell::js::subproc::run("\"" + child + "\" exit_42");
    SHELL_CHECK(r42.code == 42);
    SHELL_CHECK(r42.out == "{\"status\":\"error\",\"code\":42}");
    SHELL_CHECK(r42.err == "non-zero exit");

    auto rb = mb_shell::js::subproc::run("\"" + child + "\" both_streams");
    SHELL_CHECK(rb.code == 0);
    SHELL_CHECK(rb.out == "OUT:\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82\n");
    SHELL_CHECK(rb.err == "ERR:\xd0\xbe\xd1\x88\xd0\xb8\xd0\xb1\xd0\xba\xd0\xb0\n");

    auto closed = mb_shell::js::subproc::run("\"" + child + "\" close_stdout_then_exit");
    SHELL_CHECK(closed.out.empty());
    SHELL_CHECK(closed.err == "finished");
    SHELL_CHECK(closed.code == 7);
}

SHELL_TEST(subproc_large_pipes_no_deadlock) {
    const std::string child = test_child_exe();

    auto rl = mb_shell::js::subproc::run("\"" + child + "\" large_stdout 262144");
    SHELL_CHECK(rl.code == 0);
    SHELL_CHECK(rl.out.size() == 262144);
    SHELL_CHECK(rl.err == "done");

    auto rf = mb_shell::js::subproc::run("\"" + child + "\" flood_stderr 262144");
    SHELL_CHECK(rf.code == 0);
    SHELL_CHECK(rf.err.size() == 262144);
    SHELL_CHECK(rf.out == "tail_ok");

    auto both = mb_shell::js::subproc::run("\"" + child + "\" both_large_streams");
    SHELL_CHECK(both.code == 0);
    SHELL_CHECK(both.out.size() == 1024 * 1024);
    SHELL_CHECK(both.err.size() == 1024 * 1024);
}

SHELL_TEST(subproc_invalid_and_timeout) {
    auto missing = mb_shell::js::subproc::run("breeze_shell_nonexistent_binary_12345.exe");
    SHELL_CHECK(missing.code == -1);
    SHELL_CHECK(!missing.err.empty());

    const std::string child = test_child_exe();
    const auto t0 = std::chrono::steady_clock::now();
    auto rto = mb_shell::detail::run_subproc_with_timeout(
        "\"" + child + "\" hang 5000", 150);
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0)
                                .count();
    SHELL_CHECK(rto.code == -1);
    SHELL_CHECK(elapsed_ms < 1500);
    SHELL_CHECK(rto.err.find("timed out") != std::string::npos);
}

SHELL_TEST(subproc_returns_after_parent_exits_with_inherited_pipes) {
    const auto start = std::chrono::steady_clock::now();
    const auto result = mb_shell::detail::run_subproc_with_timeout(
        "\"" + test_child_exe() + "\" spawn_then_exit", 2000);
    SHELL_CHECK(result.code == 0);
    SHELL_CHECK(result.out == "parent exited");
    SHELL_CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
}

SHELL_TEST(subproc_nul_stdin_and_no_handle_leak) {
    const std::string child = test_child_exe();

    auto rin = mb_shell::js::subproc::run("\"" + child + "\" stdin_is_nul");
    SHELL_CHECK(rin.code == 0);
    SHELL_CHECK(rin.out.find("read=0") != std::string::npos);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    const std::wstring evtNameW =
        L"Local\\breeze_shell_n1_leak_" + std::to_wstring(GetCurrentProcessId());
    HANDLE leakEvt = CreateEventW(&sa, TRUE, FALSE, evtNameW.c_str());
    SHELL_CHECK(leakEvt != nullptr);
    const std::string handleArg =
        std::to_string(reinterpret_cast<uintptr_t>(leakEvt));
    const std::string evtName = mb_shell::wstring_to_utf8(evtNameW);
    auto rinh = mb_shell::js::subproc::run(
        "\"" + child + "\" check_handle " + handleArg + " \"" + evtName + "\"");
    CloseHandle(leakEvt);
    SHELL_CHECK(rinh.code == 0);
    SHELL_CHECK(rinh.out == "INHERITED=0");

    // Warm up once before comparing process-wide handle counts.
    mb_shell::js::subproc::run("\"" + child + "\" exit_zero");
    DWORD beforeHandles = 0, afterHandles = 0;
    SHELL_CHECK(GetProcessHandleCount(GetCurrentProcess(), &beforeHandles));
    for (int i = 0; i < 1000; ++i) {
        auto r = mb_shell::js::subproc::run("\"" + child + "\" exit_zero");
        SHELL_CHECK(r.code == 0);
    }
    for (int i = 0; i < 50; ++i) {
        auto r = mb_shell::js::subproc::run("breeze_shell_nonexistent_binary_12345.exe");
        SHELL_CHECK(r.code == -1);
    }
    SHELL_CHECK(GetProcessHandleCount(GetCurrentProcess(), &afterHandles));
    SHELL_CHECK(afterHandles <= beforeHandles);
}

SHELL_TEST(fs_unicode_and_errors) {
    // Cyrillic subdir name in UTF-8: "С‚РµСЃС‚" = \xD1\x82\xD0\xB5\xD1\x81\xD1\x82
    const std::string base =
        temp_dir_utf8(L"dir") + "/\xd1\x82\xd0\xb5\xd1\x81\xd1\x82 \xd1\x8e\xd0\xbd\xd0\xb8\xd0\xba\xd0\xbe\xd0\xb4\xd0\xb0";
    std::filesystem::path base_p(mb_shell::utf8_to_wstring(base));
    std::error_code ec;
    std::filesystem::remove_all(base_p.parent_path(), ec);

    mb_shell::js::fs::mkdir(base);
    SHELL_CHECK(mb_shell::js::fs::exists(base));
    SHELL_CHECK(mb_shell::js::fs::isdir(base));

    const std::string txtPath = base + "/\xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb.txt";
    const std::string payload = "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82\n123";
    mb_shell::js::fs::write(txtPath, payload);
    SHELL_CHECK(mb_shell::js::fs::exists(txtPath));
    SHELL_CHECK(mb_shell::js::fs::read(txtPath) == payload);

    const std::string binPath = base + "/bytes.bin";
    const std::vector<uint8_t> binData{0x00, 0xFF, 0x1A, 0x42};
    mb_shell::js::fs::write_binary(binPath, binData);
    SHELL_CHECK(mb_shell::js::fs::read_binary(binPath) == binData);

    auto entries = mb_shell::js::fs::readdir(base);
    SHELL_CHECK(entries.size() == 2);

    bool threwWrite = false;
    try {
        mb_shell::js::fs::write("Z:\\breeze_shell_nonexistent_drive_xyz\\a.txt", "x");
    } catch (const std::exception &) {
        threwWrite = true;
    }
    SHELL_CHECK(threwWrite);

    bool threwRead = false;
    try {
        mb_shell::js::fs::read(base + "/missing_file.txt");
    } catch (const std::exception &) {
        threwRead = true;
    }
    SHELL_CHECK(threwRead);

    std::filesystem::remove_all(base_p.parent_path(), ec);
}

SHELL_TEST(subproc_open_error_and_run_async) {
    bool threwOpen = false;
    try {
        mb_shell::js::subproc::open(
            "C:\\breeze_shell_nonexistent_path_12345\\missing.invalid", "");
    } catch (const std::exception &) {
        threwOpen = true;
    }
    SHELL_CHECK(threwOpen);

    std::promise<mb_shell::js::subproc_result_data> okProm;
    auto okFut = okProm.get_future();
    std::atomic_int okCalls{0};
    std::promise<mb_shell::js::subproc_result_data> errProm;
    auto errFut = errProm.get_future();
    std::atomic_int errCalls{0};

    breeze::script_context ctx;
    ctx.on_bind.push_back([&]() {
        auto &mod = ctx.js->addModule("mshell");
        mshell_bindAll(mod);
        mod.function("__night_report_subproc",
                     [&](int idx, int code, std::string out, std::string err) {
                         mb_shell::js::subproc_result_data r;
                         r.code = code;
                         r.out = std::move(out);
                         r.err = std::move(err);
                         if (idx == 0) {
                             okCalls.fetch_add(1);
                             okProm.set_value(std::move(r));
                         } else {
                             errCalls.fetch_add(1);
                             errProm.set_value(std::move(r));
                         }
                     });
    });
    ctx.reset_runtime();

    const std::string child = test_child_exe();
    std::string escapedChild;
    for (char c : child) {
        if (c == '\\' || c == '"')
            escapedChild.push_back('\\');
        escapedChild.push_back(c);
    }

    const std::string jsCode =
        "import * as mshell from 'mshell';\n"
        "mshell.subproc.run_async('\"' + \"" + escapedChild +
        "\" + '\" exit_42', (r) => mshell.__night_report_subproc(0, r.code, r.out, r.err));\n"
        "mshell.subproc.run_async('breeze_shell_nonexistent_binary_12345.exe', "
        "(r) => mshell.__night_report_subproc(1, r.code, r.out, r.err));\n";

    auto evalRes = ctx.eval_string(jsCode, "n1_async_test.js");
    SHELL_CHECK(evalRes.has_value());

    SHELL_CHECK(okFut.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    SHELL_CHECK(errFut.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    auto okRes = okFut.get();
    auto errRes = errFut.get();
    SHELL_CHECK(okCalls.load() == 1);
    SHELL_CHECK(okRes.code == 42);
    SHELL_CHECK(okRes.err == "non-zero exit");
    SHELL_CHECK(errCalls.load() == 1);
    SHELL_CHECK(errRes.code == -1);
    SHELL_CHECK(!errRes.err.empty());

    ctx.stop_event_loop_in_time(std::chrono::milliseconds(50));
}

SHELL_TEST(subproc_run_async_ignores_destroyed_runtime) {
    std::atomic_int calls{0};
    const std::string child = test_child_exe();
    std::string escapedChild;
    for (char c : child) {
        if (c == '\\' || c == '"')
            escapedChild.push_back('\\');
        escapedChild.push_back(c);
    }

    {
        breeze::script_context ctx;
        ctx.on_bind.push_back([&]() {
            auto &mod = ctx.js->addModule("mshell");
            mshell_bindAll(mod);
            mod.function("__night_dead_cb", [&]() { calls.fetch_add(1); });
        });
        ctx.reset_runtime();

        const std::string jsCode =
            "import * as mshell from 'mshell';\n"
            "mshell.subproc.run_async('\"' + \"" + escapedChild +
            "\" + '\" hang 150', () => mshell.__night_dead_cb());\n";
        auto evalRes = ctx.eval_string(jsCode, "n1_dead_runtime.js");
        SHELL_CHECK(evalRes.has_value());
        ctx.stop_event_loop_in_time(std::chrono::milliseconds(50));
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    SHELL_CHECK(calls.load() == 0);
}
