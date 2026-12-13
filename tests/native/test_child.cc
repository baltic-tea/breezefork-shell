#include <Windows.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace {
void write_all(DWORD std_handle, const std::string &data) {
    HANDLE h = GetStdHandle(std_handle);
    if (!h || h == INVALID_HANDLE_VALUE)
        return;
    const char *ptr = data.data();
    size_t remaining = data.size();
    while (remaining > 0) {
        DWORD chunk = remaining > 65536 ? 65536 : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(h, ptr, chunk, &written, nullptr) || written == 0)
            break;
        ptr += written;
        remaining -= written;
    }
}
}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        write_all(STD_ERROR_HANDLE, "missing mode\n");
        return 2;
    }

    const std::string mode = argv[1];
    if (mode == "exit_zero") {
        write_all(STD_OUTPUT_HANDLE, "ok\n");
        return 0;
    }
    if (mode == "exit_42") {
        write_all(STD_OUTPUT_HANDLE, "{\"status\":\"error\",\"code\":42}");
        write_all(STD_ERROR_HANDLE, "non-zero exit");
        return 42;
    }
    if (mode == "both_streams") {
        // Explicit UTF-8 bytes so source-file encoding never shifts test expectation.
        const std::string utf8_out =
            "OUT:\xd0\xbf\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82\n";
        const std::string utf8_err =
            "ERR:\xd0\xbe\xd1\x88\xd0\xb8\xd0\xb1\xd0\xba\xd0\xb0\n";
        write_all(STD_OUTPUT_HANDLE, utf8_out);
        write_all(STD_ERROR_HANDLE, utf8_err);
        return 0;
    }
    if (mode == "both_large_streams") {
        std::jthread stderr_writer([] {
            write_all(STD_ERROR_HANDLE, std::string(1024 * 1024, 'E'));
        });
        write_all(STD_OUTPUT_HANDLE, std::string(1024 * 1024, 'O'));
        return 0;
    }
    if (mode == "close_stdout_then_exit") {
        CloseHandle(GetStdHandle(STD_OUTPUT_HANDLE));
        Sleep(100);
        write_all(STD_ERROR_HANDLE, "finished");
        return 7;
    }
    if (mode == "large_stdout") {
        const size_t bytes = argc > 2 ? std::stoull(argv[2]) : (256 * 1024);
        write_all(STD_OUTPUT_HANDLE, std::string(bytes, 'A'));
        write_all(STD_ERROR_HANDLE, "done");
        return 0;
    }
    if (mode == "flood_stderr") {
        const size_t bytes = argc > 2 ? std::stoull(argv[2]) : (256 * 1024);
        write_all(STD_ERROR_HANDLE, std::string(bytes, 'E'));
        write_all(STD_OUTPUT_HANDLE, "tail_ok");
        return 0;
    }
    if (mode == "spawn_then_exit") {
        wchar_t self[MAX_PATH]{};
        if (!GetModuleFileNameW(nullptr, self, MAX_PATH))
            return 3;
        std::wstring command = L"\"" + std::wstring(self) + L"\" hang 5000";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child))
            return 3;
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        write_all(STD_OUTPUT_HANDLE, "parent exited");
        return 0;
    }
    if (mode == "hang") {
        const DWORD ms = argc > 2 ? static_cast<DWORD>(std::stoul(argv[2])) : 15000;
        Sleep(ms);
        return 0;
    }
    if (mode == "stdin_is_nul") {
        HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
        DWORD type = (hIn && hIn != INVALID_HANDLE_VALUE) ? GetFileType(hIn)
                                                          : FILE_TYPE_UNKNOWN;
        char buf[16]{};
        DWORD read = 0;
        BOOL ok = hIn ? ReadFile(hIn, buf, sizeof(buf), &read, nullptr) : FALSE;
        DWORD err = ok ? 0 : GetLastError();
        std::string msg = "type=" + std::to_string(type) +
                          " ok=" + std::to_string(ok ? 1 : 0) +
                          " read=" + std::to_string(read) +
                          " err=" + std::to_string(err) + "\n";
        write_all(STD_OUTPUT_HANDLE, msg);
        return 0;
    }
    if (mode == "check_handle") {
        if (argc < 3)
            return 3;
        const uintptr_t raw = std::stoull(argv[2], nullptr, 0);
        HANDLE h = reinterpret_cast<HANDLE>(raw);
        BOOL inherited = FALSE;
        if (argc >= 4 && argv[3][0] != '\0') {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, argv[3], -1, nullptr, 0);
            std::wstring wname(wlen > 0 ? static_cast<size_t>(wlen) : 0, L'\0');
            if (wlen > 0) {
                MultiByteToWideChar(CP_UTF8, 0, argv[3], -1, wname.data(), wlen);
            }
            HANDLE expected = wname.empty()
                                  ? nullptr
                                  : OpenEventW(SYNCHRONIZE, FALSE, wname.c_str());
            if (expected) {
                using compare_fn = BOOL(WINAPI *)(HANDLE, HANDLE);
                HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
                auto compare =
                    kb ? reinterpret_cast<compare_fn>(
                             GetProcAddress(kb, "CompareObjectHandles"))
                       : nullptr;
                if (compare) {
                    DWORD flags = 0;
                    inherited = GetHandleInformation(h, &flags) && compare(h, expected);
                } else {
                    DWORD flags = 0;
                    inherited = GetHandleInformation(h, &flags);
                }
                CloseHandle(expected);
            }
        } else {
            DWORD flags = 0;
            inherited = GetHandleInformation(h, &flags);
        }
        write_all(STD_OUTPUT_HANDLE, inherited ? "INHERITED=1" : "INHERITED=0");
        return 0;
    }

    write_all(STD_ERROR_HANDLE, "unknown mode: " + mode + "\n");
    return 2;
}
