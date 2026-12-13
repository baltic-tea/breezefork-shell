#include "test_runner.h"

#include "shell/script/clipboard_internal.h"
#include "shell/utils.h"

#include <Windows.h>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
struct fake_clip_env {
    struct block {
        std::vector<uint8_t> data;
        int lock_count = 0;
        bool freed = false;
    };

    std::map<HGLOBAL, block> allocs;
    uintptr_t next_handle = 0x1000;
    HGLOBAL committed = nullptr;
    bool open = false;
    bool fail_open = false;
    bool fail_empty = false;
    bool fail_alloc = false;
    bool fail_lock = false;
    bool fail_unlock = false;
    bool fail_set = false;
    bool fail_close = false;
    int close_calls = 0;

    static BOOL open_fn(void *c, HWND) {
        auto *e = static_cast<fake_clip_env *>(c);
        if (e->fail_open || e->open)
            return FALSE;
        e->open = true;
        return TRUE;
    }
    static BOOL empty_fn(void *c) {
        auto *e = static_cast<fake_clip_env *>(c);
        if (e->fail_empty)
            return FALSE;
        e->committed = nullptr;
        return TRUE;
    }
    static HANDLE set_fn(void *c, UINT fmt, HANDLE mem) {
        auto *e = static_cast<fake_clip_env *>(c);
        if (e->fail_set || fmt != CF_UNICODETEXT)
            return nullptr;
        e->committed = static_cast<HGLOBAL>(mem);
        return mem;
    }
    static BOOL close_fn(void *c) {
        auto *e = static_cast<fake_clip_env *>(c);
        e->close_calls++;
        e->open = false;
        return e->fail_close ? FALSE : TRUE;
    }
    static HANDLE get_fn(void *c, UINT fmt) {
        auto *e = static_cast<fake_clip_env *>(c);
        return (fmt == CF_UNICODETEXT) ? e->committed : nullptr;
    }
    static void *lock_fn(void *c, HANDLE mem) {
        auto *e = static_cast<fake_clip_env *>(c);
        if (e->fail_lock)
            return nullptr;
        auto it = e->allocs.find(static_cast<HGLOBAL>(mem));
        if (it == e->allocs.end() || it->second.freed)
            return nullptr;
        it->second.lock_count++;
        return it->second.data.data();
    }
    static BOOL unlock_fn(void *c, HANDLE mem, DWORD *out_err) {
        auto *e = static_cast<fake_clip_env *>(c);
        auto it = e->allocs.find(static_cast<HGLOBAL>(mem));
        if (it != e->allocs.end() && it->second.lock_count > 0)
            it->second.lock_count--;
        if (e->fail_unlock) {
            if (out_err)
                *out_err = ERROR_INVALID_HANDLE;
            return FALSE;
        }
        // Win32: lock count reaching 0 returns FALSE with ERROR_SUCCESS.
        if (out_err)
            *out_err = ERROR_SUCCESS;
        return FALSE;
    }
    static SIZE_T size_fn(void *c, HANDLE mem) {
        auto *e = static_cast<fake_clip_env *>(c);
        auto it = e->allocs.find(static_cast<HGLOBAL>(mem));
        return (it != e->allocs.end() && !it->second.freed)
                   ? it->second.data.size()
                   : 0;
    }
    static HGLOBAL alloc_fn(void *c, UINT, SIZE_T bytes) {
        auto *e = static_cast<fake_clip_env *>(c);
        if (e->fail_alloc)
            return nullptr;
        HGLOBAL h = reinterpret_cast<HGLOBAL>(e->next_handle += 0x10);
        e->allocs[h] = block{std::vector<uint8_t>(bytes, 0), 0, false};
        return h;
    }
    static HGLOBAL free_fn(void *c, HGLOBAL mem) {
        auto *e = static_cast<fake_clip_env *>(c);
        auto it = e->allocs.find(mem);
        SHELL_CHECK(it != e->allocs.end());
        SHELL_CHECK(!it->second.freed);  // Never double-free
        it->second.freed = true;
        return nullptr;
    }
    static HWND owner_fn(void *) { return reinterpret_cast<HWND>(0x1234); }

    mb_shell::detail::clipboard_ops ops() {
        return {
            .ctx = this,
            .open_clipboard = open_fn,
            .empty_clipboard = empty_fn,
            .set_clipboard_data = set_fn,
            .close_clipboard = close_fn,
            .get_clipboard_data = get_fn,
            .global_lock = lock_fn,
            .global_unlock = unlock_fn,
            .global_size = size_fn,
            .global_alloc = alloc_fn,
            .global_free = free_fn,
            .owner_hwnd = owner_fn,
        };
    }

    size_t unfreed_noncommitted_count() const {
        size_t n = 0;
        for (const auto &[h, b] : allocs) {
            if (!b.freed && h != committed)
                ++n;
        }
        return n;
    }
};
}  // namespace

SHELL_TEST(clipboard_unicode_roundtrip_and_unlock_semantics) {
    fake_clip_env env;
    auto ops = env.ops();
    std::string diag;

    const std::string samples[] = {
        "",
        "ASCII plain text",
        "multi\r\nline\ntext",
        std::string(512 * 1024, 'x'),
        "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82, \xd0\xbc\xd0\xb8\xd1\x80!",
        "\xe4\xb8\xad\xe6\x96\x87\xe6\xb5\x8b\xe8\xaf\x95",
        "\xf0\x9f\x8c\x99\xf0\x9f\x9a\x80 Tokyo Night",
    };

    for (const auto &s : samples) {
        env.committed = nullptr;
        env.allocs.clear();
        auto rc = mb_shell::detail::put_unicode_clipboard(s, ops, diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::ok);
        SHELL_CHECK(diag.empty());
        SHELL_CHECK(!env.open);
        SHELL_CHECK(env.committed != nullptr);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
        SHELL_CHECK(mb_shell::detail::read_unicode_clipboard(ops) == s);
        SHELL_CHECK(!env.open);
    }
}

SHELL_TEST(clipboard_error_paths_no_double_free_or_leak) {
    const std::string secret = "SENSITIVE_CLIP_SECRET_VALUE";

    for (auto fault : {&fake_clip_env::fail_alloc, &fake_clip_env::fail_lock}) {
        fake_clip_env env;
        env.*fault = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard(secret, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!env.open);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
    }
    {
        fake_clip_env env;
        env.fail_open = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard(secret, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!diag.empty());
        SHELL_CHECK(diag.find(secret) == std::string::npos);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
    }
    {
        fake_clip_env env;
        env.fail_empty = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard(secret, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!env.open);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
    }
    {
        fake_clip_env env;
        env.fail_set = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard(secret, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!env.open);
        SHELL_CHECK(env.committed == nullptr);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
    }
    {
        fake_clip_env env;
        env.fail_unlock = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard(secret, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
    }
    {
        // Committed then CloseClipboard failed -> returns committed_close_failed & does NOT free OS-owned mem.
        fake_clip_env env;
        env.fail_close = true;
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard("hello", env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::committed_close_failed);
        SHELL_CHECK(env.committed != nullptr);
        SHELL_CHECK(env.unfreed_noncommitted_count() == 0);
        SHELL_CHECK(diag.find("hello") == std::string::npos);
    }
    {
        // Unterminated CF_UNICODETEXT buffer must respect GlobalSize without OOB read.
        fake_clip_env env;
        auto ops = env.ops();
        HGLOBAL h = ops.global_alloc(ops.ctx, GMEM_MOVEABLE, 2 * sizeof(wchar_t));
        auto *w = static_cast<wchar_t *>(ops.global_lock(ops.ctx, h));
        w[0] = L'A';
        w[1] = L'B';
        DWORD unused = 0;
        ops.global_unlock(ops.ctx, h, &unused);
        env.committed = h;
        SHELL_CHECK(mb_shell::detail::read_unicode_clipboard(ops).empty());
    }
    {
        // Embedded NUL byte must be rejected before any GlobalAlloc.
        fake_clip_env env;
        std::string diag;
        const std::string withNul("ab\0cd", 5);
        auto rc = mb_shell::detail::put_unicode_clipboard(withNul, env.ops(), diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!diag.empty());
        SHELL_CHECK(env.allocs.empty());
        SHELL_CHECK(!env.open);
    }
    {
        // Missing owner HWND must be rejected before any GlobalAlloc.
        fake_clip_env env;
        auto ops = env.ops();
        ops.owner_hwnd = [](void *) -> HWND { return nullptr; };
        std::string diag;
        auto rc = mb_shell::detail::put_unicode_clipboard("hello", ops, diag);
        SHELL_CHECK(rc == mb_shell::detail::clipboard_copy_result::failed);
        SHELL_CHECK(!diag.empty());
        SHELL_CHECK(env.allocs.empty());
    }
    {
        // Odd GlobalSize: unterminated 3-byte buffer returns empty; terminated 5-byte returns "A".
        fake_clip_env env;
        auto ops = env.ops();
        HGLOBAL hUnterm = ops.global_alloc(ops.ctx, GMEM_MOVEABLE, 3);
        auto *pUnterm = static_cast<uint8_t *>(ops.global_lock(ops.ctx, hUnterm));
        pUnterm[0] = 'A';
        pUnterm[1] = 0;
        pUnterm[2] = 'B';
        DWORD unused = 0;
        ops.global_unlock(ops.ctx, hUnterm, &unused);
        env.committed = hUnterm;
        SHELL_CHECK(mb_shell::detail::read_unicode_clipboard(ops).empty());

        HGLOBAL hTerm = ops.global_alloc(ops.ctx, GMEM_MOVEABLE, 5);
        auto *pTerm = static_cast<uint8_t *>(ops.global_lock(ops.ctx, hTerm));
        pTerm[0] = 'A';
        pTerm[1] = 0;
        pTerm[2] = 0;
        pTerm[3] = 0;
        pTerm[4] = 0x7F;
        ops.global_unlock(ops.ctx, hTerm, &unused);
        env.committed = hTerm;
        SHELL_CHECK(mb_shell::detail::read_unicode_clipboard(ops) == "A");
    }
}
