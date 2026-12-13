#include "test_runner.h"

#include "shell/config.h"

#include <Windows.h>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

SHELL_TEST(smoke_harness_runs) {
    SHELL_CHECK(1 + 1 == 2);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);

    wchar_t tmp[MAX_PATH]{};
    const auto tmpLength = GetTempPathW(MAX_PATH, tmp);
    if (!tmpLength || tmpLength >= MAX_PATH) {
        std::cerr << "Cannot identify test temporary directory\n";
        return 1;
    }
    const std::filesystem::path dataDir =
        std::filesystem::path(tmp) /
        (L"breeze_shell_test_data_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    if (!std::filesystem::create_directory(dataDir, ec) ||
        !SetEnvironmentVariableW(L"BREEZE_DATA_DIR", dataDir.c_str())) {
        std::cerr << "Cannot initialize isolated test data directory\n";
        return 1;
    }
    if (!mb_shell::config::current) {
        mb_shell::config::current = std::make_unique<mb_shell::config>();
    }

    std::string filter = (argc > 1 && argv[1]) ? argv[1] : "";
    int passed = 0;
    int failed = 0;
    int ran = 0;

    for (const auto &tc : shell_test::registry()) {
        if (!filter.empty() && std::string(tc.name).find(filter) == std::string::npos) {
            continue;
        }
        ++ran;
        try {
            tc.fn();
            std::cout << "[PASS] " << tc.name << std::endl;
            ++passed;
        } catch (const std::exception &e) {
            std::cerr << "[FAIL] " << tc.name << ": " << e.what() << std::endl;
            ++failed;
        } catch (...) {
            std::cerr << "[FAIL] " << tc.name << ": unknown exception" << std::endl;
            ++failed;
        }
    }

    std::filesystem::remove_all(dataDir, ec);
    std::cout << "Summary: ran=" << ran << " passed=" << passed
              << " failed=" << failed << std::endl;
    return (ran == 0 || failed > 0) ? 1 : 0;
}
