#include "test_runner.h"

#include "inject/crash_detection.h"
#include "shell/config.h"

SHELL_TEST(recovery_recognizes_local_crash_marker_and_burst) {
    const auto path = mb_shell::config::data_directory() / L"test-crash.txt";
    std::ofstream(path) << "code=C0000005\nmodule=shell.dll\n"
                           "first_breeze_frame=0\nbreeze_frames=3\n"
                           "uptime_ms=250\n";

    const auto marker = mb_shell::read_crash_marker(path);
    SHELL_CHECK(marker.has_value());
    SHELL_CHECK(marker->code == 0xC0000005u);
    SHELL_CHECK(marker->uptime_ms == 250);
    SHELL_CHECK(mb_shell::blame_crash(marker->code, marker) ==
                mb_shell::crash_blame::breeze);

    using namespace std::chrono_literals;
    mb_shell::crash_window burst(3, 10s);
    const auto now = mb_shell::crash_window::clock::time_point{};
    SHELL_CHECK(!burst.record(now));
    SHELL_CHECK(!burst.record(now + 2s));
    SHELL_CHECK(burst.record(now + 3s));
    SHELL_CHECK(!burst.record(now + 14s));
}
