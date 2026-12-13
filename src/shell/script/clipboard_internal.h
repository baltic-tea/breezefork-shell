#pragma once

#include <Windows.h>
#include <cstddef>
#include <string>

namespace mb_shell::detail {

enum class clipboard_copy_result {
    ok,
    committed_close_failed,
    failed,
};

struct clipboard_ops {
    void *ctx = nullptr;
    BOOL (*open_clipboard)(void *ctx, HWND owner) = nullptr;
    BOOL (*empty_clipboard)(void *ctx) = nullptr;
    HANDLE (*set_clipboard_data)(void *ctx, UINT format, HANDLE mem) = nullptr;
    BOOL (*close_clipboard)(void *ctx) = nullptr;
    HANDLE (*get_clipboard_data)(void *ctx, UINT format) = nullptr;
    void *(*global_lock)(void *ctx, HANDLE mem) = nullptr;
    BOOL (*global_unlock)(void *ctx, HANDLE mem, DWORD *out_err) = nullptr;
    SIZE_T (*global_size)(void *ctx, HANDLE mem) = nullptr;
    HGLOBAL (*global_alloc)(void *ctx, UINT flags, SIZE_T bytes) = nullptr;
    HGLOBAL (*global_free)(void *ctx, HGLOBAL mem) = nullptr;
    HWND (*owner_hwnd)(void *ctx) = nullptr;
};

clipboard_copy_result put_unicode_clipboard(const std::string &utf8,
                                            const clipboard_ops &ops,
                                            std::string &diag_err);

std::string read_unicode_clipboard(const clipboard_ops &ops);

}  // namespace mb_shell::detail
