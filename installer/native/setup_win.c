// Thin Win32 layer for the per-user Marrow Launcher installer and uninstaller.
// Covers TaskDialogIndirect pages, RT_RCDATA resource extraction, known folders,
// graceful WM_CLOSE of running copies in the target directory, HKCU registration,
// shortcuts, reparse-safe directory removal, and detached uninstall cleanup.
#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000000
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS

#include <windows.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <initguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <knownfolders.h>

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MARROW_UNINSTALL_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MarrowLauncher"
#define MARROW_SCHEME_KEY    L"Software\\Classes\\marrow"
#define MARROW_SCHEME_CMD    L"Software\\Classes\\marrow\\shell\\open\\command"
#define MARROW_LNK_NAME      L"Marrow Launcher.lnk"
#define MARROW_TEMP_PREFIX   L"marrow-uninst-"
// Keep in sync with DIR_LEN_MAX in installer/args.blood.
#define MARROW_DIR_LEN_MAX   180

static wchar_t *utf8_to_wide(const uint8_t *s, size_t len) {
    if (len == 0) {
        return (wchar_t *)calloc(1, sizeof(wchar_t));
    }
    if (!s || len > (size_t)INT_MAX || memchr(s, 0, len) != NULL) return NULL;
    int need = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, NULL, 0);
    if (need <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc(((size_t)need + 1) * sizeof(wchar_t));
    if (!w) return NULL;
    int got = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)len, w, need);
    if (got != need) {
        free(w);
        return NULL;
    }
    w[need] = L'\0';
    return w;
}

static uint64_t wide_to_utf8_buf(const wchar_t *w, uint8_t *out, size_t cap) {
    if (!w || !w[0]) return 0;
    size_t wlen = wcslen(w);
    if (wlen > (size_t)INT_MAX) return 0;
    int need = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)wlen, NULL, 0, NULL, NULL);
    if (need <= 0) return 0;
    size_t len = (size_t)need;
    if (out && cap >= len) {
        int got = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w, (int)wlen, (char *)out, (int)len, NULL, NULL);
        if (got != need) return 0;
    }
    return (uint64_t)len;
}

static int weq_ci(const wchar_t *a, const wchar_t *b) {
    if (!a || !b) return 0;
    return CompareStringOrdinal(a, -1, b, -1, TRUE) == CSTR_EQUAL;
}

static int wprefix_ci(const wchar_t *s, const wchar_t *prefix, size_t plen) {
    if (!s || !prefix || plen > (size_t)INT_MAX) return 0;
    if (wcslen(s) < plen) return 0;
    return CompareStringOrdinal(s, (int)plen, prefix, (int)plen, TRUE) == CSTR_EQUAL;
}

static int is_drive_path_w(const wchar_t *p) {
    if (!p) return 0;
    return ((p[0] >= L'A' && p[0] <= L'Z') || (p[0] >= L'a' && p[0] <= L'z')) &&
           p[1] == L':' && p[2] == L'\\';
}

static wchar_t *wdup(const wchar_t *s) {
    if (!s) return NULL;
    size_t n = wcslen(s) + 1;
    wchar_t *p = (wchar_t *)malloc(n * sizeof(wchar_t));
    if (p) memcpy(p, s, n * sizeof(wchar_t));
    return p;
}

static wchar_t *wjoin(const wchar_t *a, const wchar_t *b) {
    size_t la = wcslen(a);
    size_t lb = wcslen(b);
    int need_sep = (la > 0 && a[la - 1] != L'\\' && a[la - 1] != L'/') ? 1 : 0;
    wchar_t *p = (wchar_t *)malloc((la + (size_t)need_sep + lb + 1) * sizeof(wchar_t));
    if (!p) return NULL;
    memcpy(p, a, la * sizeof(wchar_t));
    if (need_sep) p[la] = L'\\';
    memcpy(p + la + need_sep, b, (lb + 1) * sizeof(wchar_t));
    return p;
}

static void trim_trailing_sep(wchar_t *p) {
    if (!p) return;
    size_t n = wcslen(p);
    while (n > 3 && (p[n - 1] == L'\\' || p[n - 1] == L'/')) {
        p[--n] = L'\0';
    }
}

static void norm_slashes(wchar_t *p) {
    if (!p) return;
    for (size_t i = 0; p[i]; i++) {
        if (p[i] == L'/') p[i] = L'\\';
    }
    trim_trailing_sep(p);
}

static int same_path_w(const wchar_t *a, const wchar_t *b) {
    if (!a || !b) return 0;
    wchar_t *na = wdup(a);
    wchar_t *nb = wdup(b);
    if (!na || !nb) {
        free(na);
        free(nb);
        return 0;
    }
    norm_slashes(na);
    norm_slashes(nb);
    int eq = weq_ci(na, nb);
    free(na);
    free(nb);
    return eq;
}

static int is_inside_w(const wchar_t *child, const wchar_t *dir) {
    if (!child || !dir) return 0;
    wchar_t *nc = wdup(child);
    wchar_t *nd = wdup(dir);
    if (!nc || !nd) {
        free(nc);
        free(nd);
        return 0;
    }
    norm_slashes(nc);
    norm_slashes(nd);
    size_t dl = wcslen(nd);
    size_t cl = wcslen(nc);
    int inside = 0;
    if (dl > 0 && cl >= dl && wprefix_ci(nc, nd, dl)) {
        if (cl == dl || nd[dl - 1] == L'\\' || nc[dl] == L'\\') {
            inside = 1;
        }
    }
    free(nc);
    free(nd);
    return inside;
}

uint32_t marrow_setup_is_inside(const uint8_t *child, size_t child_len,
                                const uint8_t *parent, size_t parent_len) {
    wchar_t *wc = utf8_to_wide(child, child_len);
    wchar_t *wp = utf8_to_wide(parent, parent_len);
    if (!wc || !wp) {
        free(wc);
        free(wp);
        return 0;
    }
    int inside = is_inside_w(wc, wp);
    free(wc);
    free(wp);
    return inside ? 1u : 0u;
}

static wchar_t *get_known_folder_w(REFKNOWNFOLDERID id) {
    PWSTR raw = NULL;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, NULL, &raw)) || !raw) {
        return NULL;
    }
    wchar_t *copy = wdup(raw);
    CoTaskMemFree(raw);
    if (copy) norm_slashes(copy);
    return copy;
}

static wchar_t *get_self_path_w(void) {
    DWORD cap = 512;
    for (int tries = 0; tries < 6; tries++) {
        wchar_t *buf = (wchar_t *)malloc(cap * sizeof(wchar_t));
        if (!buf) return NULL;
        DWORD n = GetModuleFileNameW(NULL, buf, cap);
        if (n > 0 && n < cap) {
            buf[n] = L'\0';
            return buf;
        }
        free(buf);
        if (n == 0) return NULL;
        cap *= 2;
    }
    return NULL;
}

static wchar_t *get_temp_dir_w(void) {
    DWORD need = GetTempPathW(0, NULL);
    if (need == 0) return NULL;
    wchar_t *buf = (wchar_t *)malloc(((size_t)need + 2) * sizeof(wchar_t));
    if (!buf) return NULL;
    DWORD got = GetTempPathW(need + 1, buf);
    if (got == 0 || got > need) {
        free(buf);
        return NULL;
    }
    buf[got] = L'\0';
    norm_slashes(buf);
    return buf;
}

uint32_t marrow_setup_pid(void) {
    return (uint32_t)GetCurrentProcessId();
}

uint64_t marrow_setup_self_path(uint8_t *out, size_t cap) {
    wchar_t *p = get_self_path_w();
    if (!p) return 0;
    uint64_t n = wide_to_utf8_buf(p, out, cap);
    free(p);
    return n;
}

uint64_t marrow_setup_known_folder(uint32_t kind, uint8_t *out, size_t cap) {
    wchar_t *p = NULL;
    switch (kind) {
        case 0: {
            p = get_known_folder_w(&FOLDERID_UserProgramFiles);
            if (!p) {
                wchar_t *local = get_known_folder_w(&FOLDERID_LocalAppData);
                if (local) {
                    p = wjoin(local, L"Programs");
                    free(local);
                }
            }
            break;
        }
        case 1: p = get_known_folder_w(&FOLDERID_LocalAppData); break;
        case 2: p = get_known_folder_w(&FOLDERID_RoamingAppData); break;
        case 3: p = get_known_folder_w(&FOLDERID_Profile); break;
        case 4: p = get_known_folder_w(&FOLDERID_Desktop); break;
        case 5: p = get_known_folder_w(&FOLDERID_Documents); break;
        case 6: p = get_known_folder_w(&FOLDERID_Downloads); break;
        case 7: p = get_known_folder_w(&FOLDERID_Windows); break;
        case 8: p = get_known_folder_w(&FOLDERID_ProgramFiles); break;
        case 9: p = get_known_folder_w(&FOLDERID_ProgramFilesX86); break;
        case 10: p = get_known_folder_w(&FOLDERID_Programs); break;
        case 11: p = get_temp_dir_w(); break;
        default: return 0;
    }
    if (!p) return 0;
    uint64_t n = wide_to_utf8_buf(p, out, cap);
    free(p);
    return n;
}

static wchar_t *final_drive_path_w(HANDLE h) {
    DWORD cap = 512;
    for (int tries = 0; tries < 6; tries++) {
        wchar_t *buf = (wchar_t *)malloc(cap * sizeof(wchar_t));
        if (!buf) return NULL;
        DWORD got = GetFinalPathNameByHandleW(h, buf, cap, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (got == 0) {
            free(buf);
            return NULL;
        }
        if (got < cap) {
            buf[got] = L'\0';
            // Accept only local drive paths (\\?\X:\...); reject \\?\UNC\ and device paths.
            if (got >= 7 && buf[0] == L'\\' && buf[1] == L'\\' && buf[2] == L'?' && buf[3] == L'\\' &&
                is_drive_path_w(buf + 4)) {
                wchar_t *plain = wdup(buf + 4);
                free(buf);
                if (plain) norm_slashes(plain);
                return plain;
            }
            free(buf);
            return NULL;
        }
        free(buf);
        cap = got + 2;
    }
    return NULL;
}

// Resolves `w` to a canonical local drive path, expanding 8.3 short names and resolving
// symlinks/junctions on the deepest existing ancestor prefix via GetFinalPathNameByHandleW.
// Returns NULL (fail closed) on UNC/device paths, dangling reparse points, or access errors.
static wchar_t *resolve_full_path_w(const wchar_t *w) {
    if (!w || !w[0]) return NULL;
    DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
    if (need == 0) return NULL;
    wchar_t *full = (wchar_t *)malloc(((size_t)need + 1) * sizeof(wchar_t));
    if (!full) return NULL;
    DWORD got = GetFullPathNameW(w, need + 1, full, NULL);
    if (got == 0 || got > need) {
        free(full);
        return NULL;
    }
    norm_slashes(full);
    if (!is_drive_path_w(full)) {
        free(full);
        return NULL;
    }

    size_t flen = wcslen(full);
    wchar_t *prefix = wdup(full);
    if (!prefix) {
        free(full);
        return NULL;
    }
    size_t plen = flen;
    wchar_t *resolved = NULL;
    for (;;) {
        HANDLE h = CreateFileW(prefix, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            wchar_t *base = final_drive_path_w(h);
            CloseHandle(h);
            if (base) {
                if (plen < flen) {
                    const wchar_t *tail = full + plen;
                    while (*tail == L'\\') tail++;
                    resolved = *tail ? wjoin(base, tail) : wdup(base);
                    free(base);
                } else {
                    resolved = base;
                }
            }
            break;
        }
        DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            break;
        }
        // Fail closed on a dangling symlink or junction.
        DWORD attr = GetFileAttributesW(prefix);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
            break;
        }
        if (plen <= 3) break;
        while (plen > 3 && prefix[plen - 1] != L'\\') plen--;
        if (plen > 3) plen--;
        prefix[plen] = L'\0';
    }
    free(prefix);
    free(full);
    if (!resolved) return NULL;
    norm_slashes(resolved);
    return resolved;
}

uint64_t marrow_setup_full_path(const uint8_t *path, size_t len, uint8_t *out, size_t cap) {
    wchar_t *w = utf8_to_wide(path, len);
    if (!w || !w[0]) {
        free(w);
        return 0;
    }
    wchar_t *resolved = resolve_full_path_w(w);
    free(w);
    if (!resolved) return 0;
    uint64_t n = wide_to_utf8_buf(resolved, out, cap);
    free(resolved);
    return n;
}

uint32_t marrow_setup_is_reparse(const uint8_t *path, size_t len) {
    wchar_t *w = utf8_to_wide(path, len);
    if (!w || !w[0]) {
        free(w);
        return 1u;
    }
    DWORD attr = GetFileAttributesW(w);
    free(w);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) ? 0u : 1u;
    }
    return (attr & FILE_ATTRIBUTE_REPARSE_POINT) ? 1u : 0u;
}

uint32_t marrow_setup_has_resource(uint32_t id) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    return r != NULL ? 1u : 0u;
}

uint64_t marrow_setup_read_resource(uint32_t id, uint8_t *out, size_t cap) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return 0;
    DWORD sz = SizeofResource(NULL, r);
    HGLOBAL g = LoadResource(NULL, r);
    if (!g) return 0;
    const void *data = LockResource(g);
    if (!data) return 0;
    if (out && cap >= (size_t)sz && sz > 0) {
        memcpy(out, data, (size_t)sz);
    }
    return (uint64_t)sz;
}

uint32_t marrow_setup_dump_resource(uint32_t id, const uint8_t *dst, size_t dst_len) {
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return 0;
    DWORD sz = SizeofResource(NULL, r);
    HGLOBAL g = LoadResource(NULL, r);
    if (!g || sz == 0) return 0;
    const uint8_t *data = (const uint8_t *)LockResource(g);
    if (!data) return 0;

    wchar_t *wdst = utf8_to_wide(dst, dst_len);
    if (!wdst) return 0;

    HANDLE f = CreateFileW(wdst, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        free(wdst);
        return 0;
    }

    DWORD off = 0;
    int ok = 1;
    while (off < sz) {
        DWORD chunk = sz - off;
        if (chunk > (1u << 20)) chunk = (1u << 20);
        DWORD wrote = 0;
        if (!WriteFile(f, data + off, chunk, &wrote, NULL) || wrote == 0) {
            ok = 0;
            break;
        }
        off += wrote;
    }
    if (ok && !FlushFileBuffers(f)) ok = 0;
    CloseHandle(f);
    if (!ok) DeleteFileW(wdst);
    free(wdst);
    return ok ? 1u : 0u;
}

static size_t find_running_pids_w(const wchar_t *dir, DWORD *pids, size_t max_pids) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    DWORD self = GetCurrentProcessId();
    size_t count = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0 || pe.th32ProcessID == self) continue;
            if (!weq_ci(pe.szExeFile, L"Marrow.exe") &&
                !weq_ci(pe.szExeFile, L"keeper.exe")) {
                continue;
            }
            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!hp) continue;
            wchar_t img[1024];
            DWORD ilen = (DWORD)(sizeof(img) / sizeof(img[0]));
            BOOL got = QueryFullProcessImageNameW(hp, 0, img, &ilen);
            CloseHandle(hp);
            if (got && is_inside_w(img, dir)) {
                if (count < max_pids) pids[count] = pe.th32ProcessID;
                count++;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return count;
}

typedef struct {
    const DWORD *pids;
    size_t count;
} CloseCtx;

static BOOL CALLBACK post_close_cb(HWND hwnd, LPARAM lp) {
    const CloseCtx *ctx = (const CloseCtx *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    for (size_t i = 0; i < ctx->count; i++) {
        if (ctx->pids[i] == pid) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;
        }
    }
    return TRUE;
}

uint32_t marrow_setup_is_running(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir) return 0;
    DWORD pids[4];
    size_t n = find_running_pids_w(wdir, pids, 4);
    free(wdir);
    return n > 0 ? 1u : 0u;
}

uint32_t marrow_setup_close_running(const uint8_t *dir, size_t dir_len, uint32_t timeout_ms) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir) return 0;
    ULONGLONG start = GetTickCount64();
    int posted = 0;
    for (;;) {
        DWORD pids[64];
        size_t n = find_running_pids_w(wdir, pids, 64);
        if (n == 0) {
            free(wdir);
            return 1u;
        }
        if (!posted) {
            CloseCtx ctx = { pids, n < 64 ? n : 64 };
            EnumWindows(post_close_cb, (LPARAM)&ctx);
            posted = 1;
        }
        if (GetTickCount64() - start >= (ULONGLONG)timeout_ms) {
            free(wdir);
            return 0u;
        }
        Sleep(100);
    }
}

uint32_t marrow_setup_wait_pid(uint32_t pid, uint32_t timeout_ms) {
    if (pid == 0) return 1u;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!h) {
        return GetLastError() == ERROR_INVALID_PARAMETER ? 1u : 0u;
    }
    DWORD r = WaitForSingleObject(h, (DWORD)timeout_ms);
    CloseHandle(h);
    return r == WAIT_OBJECT_0 ? 1u : 0u;
}

static int remove_tree_w(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) ? 1 : 0;
    }
    if ((attr & FILE_ATTRIBUTE_READONLY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        SetFileAttributesW(path, attr & ~FILE_ATTRIBUTE_READONLY);
    }
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return DeleteFileW(path) ? 1 : 0;
    }
    // Never follow junctions or directory symlinks.
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
        return RemoveDirectoryW(path) ? 1 : 0;
    }
    wchar_t *pat = wjoin(path, L"*");
    if (!pat) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    free(pat);
    int ok = 1;
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            wchar_t *child = wjoin(path, fd.cFileName);
            if (!child) {
                ok = 0;
                continue;
            }
            if (!remove_tree_w(child)) ok = 0;
            free(child);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (!RemoveDirectoryW(path)) ok = 0;
    return ok;
}

static int is_deferred_uninstall_entry_w(const wchar_t *name) {
    return weq_ci(name, L"Uninstall.exe") || weq_ci(name, L".marrow-installed");
}

// Removes path, deferring top-level Uninstall.exe and .marrow-installed until every other entry
// is gone so a locked file leaves a retryable installation instead of an orphaned folder.
static int remove_install_tree_w(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) ? 1 : 0;
    }
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return remove_tree_w(path);
    }
    if (attr & FILE_ATTRIBUTE_READONLY) {
        SetFileAttributesW(path, attr & ~FILE_ATTRIBUTE_READONLY);
    }
    wchar_t *pat = wjoin(path, L"*");
    if (!pat) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    free(pat);
    int ok = 1;
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (is_deferred_uninstall_entry_w(fd.cFileName)) continue;
            wchar_t *child = wjoin(path, fd.cFileName);
            if (!child) {
                ok = 0;
                continue;
            }
            if (!remove_tree_w(child)) ok = 0;
            free(child);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (!ok) return 0;
    static const wchar_t *const tail[2] = { L"Uninstall.exe", L".marrow-installed" };
    for (size_t i = 0; i < 2; i++) {
        wchar_t *child = wjoin(path, tail[i]);
        if (!child) return 0;
        int done = remove_tree_w(child);
        free(child);
        if (!done) return 0;
    }
    return RemoveDirectoryW(path) ? 1 : 0;
}

uint32_t marrow_setup_remove_tree(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir || !wdir[0]) {
        free(wdir);
        return 0;
    }
    int ok = remove_install_tree_w(wdir);
    free(wdir);
    return ok ? 1u : 0u;
}

static uint64_t dir_size_bytes_w(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    wchar_t *pat = wjoin(path, L"*");
    if (!pat) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    free(pat);
    uint64_t total = 0;
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                wchar_t *child = wjoin(path, fd.cFileName);
                if (child) {
                    total += dir_size_bytes_w(child);
                    free(child);
                }
            } else {
                total += ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    return total;
}

uint64_t marrow_setup_dir_size_kb(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir) return 0;
    uint64_t bytes = dir_size_bytes_w(wdir);
    free(wdir);
    return (bytes + 1023u) / 1024u;
}

static int create_shortcut_w(const wchar_t *lnk, const wchar_t *target, const wchar_t *workdir) {
    IShellLinkW *sl = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl);
    if (FAILED(hr) || !sl) return 0;
    IShellLinkW_SetPath(sl, target);
    IShellLinkW_SetWorkingDirectory(sl, workdir);
    IShellLinkW_SetIconLocation(sl, target, 0);
    IShellLinkW_SetDescription(sl, L"Marrow Launcher");
    IPersistFile *pf = NULL;
    int ok = 0;
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf)) && pf) {
        if (SUCCEEDED(IPersistFile_Save(pf, lnk, TRUE))) ok = 1;
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
    return ok;
}

static void remove_shortcut_if_target_w(const wchar_t *lnk, const wchar_t *target) {
    DWORD attr = GetFileAttributesW(lnk);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return;
    IShellLinkW *sl = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&sl)) || !sl) {
        return;
    }
    IPersistFile *pf = NULL;
    int match = 0;
    if (SUCCEEDED(IShellLinkW_QueryInterface(sl, &IID_IPersistFile, (void **)&pf)) && pf) {
        if (SUCCEEDED(IPersistFile_Load(pf, lnk, STGM_READ))) {
            wchar_t got[1024] = { 0 };
            if (SUCCEEDED(IShellLinkW_GetPath(sl, got, 1024, NULL, SLGP_RAWPATH)) && got[0]) {
                if (same_path_w(got, target)) match = 1;
            }
            if (!match && SUCCEEDED(IShellLinkW_GetPath(sl, got, 1024, NULL, 0)) && got[0]) {
                if (same_path_w(got, target)) match = 1;
            }
        }
        IPersistFile_Release(pf);
    }
    IShellLinkW_Release(sl);
    if (match) DeleteFileW(lnk);
}

static int reg_set_sz(HKEY k, const wchar_t *name, const wchar_t *val) {
    DWORD bytes = (DWORD)((wcslen(val) + 1) * sizeof(wchar_t));
    return RegSetValueExW(k, name, 0, REG_SZ, (const BYTE *)val, bytes) == ERROR_SUCCESS;
}

static int reg_set_dword(HKEY k, const wchar_t *name, DWORD val) {
    return RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&val, sizeof(val)) == ERROR_SUCCESS;
}

static wchar_t *reg_get_sz(HKEY root, const wchar_t *subkey, const wchar_t *name) {
    HKEY k = NULL;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &k) != ERROR_SUCCESS) return NULL;
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(k, name, NULL, &type, NULL, &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t) || bytes > 65536) {
        RegCloseKey(k);
        return NULL;
    }
    wchar_t *buf = (wchar_t *)calloc((bytes / sizeof(wchar_t)) + 2, sizeof(wchar_t));
    if (!buf) {
        RegCloseKey(k);
        return NULL;
    }
    if (RegQueryValueExW(k, name, NULL, &type, (BYTE *)buf, &bytes) != ERROR_SUCCESS) {
        free(buf);
        RegCloseKey(k);
        return NULL;
    }
    RegCloseKey(k);
    return buf;
}

uint32_t marrow_setup_register(const uint8_t *dir, size_t dir_len,
                               const uint8_t *ver, size_t ver_len,
                               uint32_t size_kb, uint32_t desktop_shortcut) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    wchar_t *wver = utf8_to_wide(ver, ver_len);
    if (!wdir || !wver) {
        free(wdir);
        free(wver);
        return 0;
    }
    norm_slashes(wdir);
    wchar_t *exe = wjoin(wdir, L"Marrow.exe");
    wchar_t *uninst = wjoin(wdir, L"Uninstall.exe");
    if (!exe || !uninst) {
        free(wdir); free(wver); free(exe); free(uninst);
        return 0;
    }

    HRESULT com_hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int need_uninit = (com_hr == S_OK || com_hr == S_FALSE);
    int ok = 1;

    wchar_t *programs = get_known_folder_w(&FOLDERID_Programs);
    if (programs) {
        CreateDirectoryW(programs, NULL);
        wchar_t *lnk = wjoin(programs, MARROW_LNK_NAME);
        if (!lnk || !create_shortcut_w(lnk, exe, wdir)) ok = 0;
        free(lnk);
        free(programs);
    } else {
        ok = 0;
    }

    if (desktop_shortcut) {
        wchar_t *desktop = get_known_folder_w(&FOLDERID_Desktop);
        if (desktop) {
            wchar_t *lnk = wjoin(desktop, MARROW_LNK_NAME);
            if (!lnk || !create_shortcut_w(lnk, exe, wdir)) ok = 0;
            free(lnk);
            free(desktop);
        }
    }

    if (need_uninit) CoUninitialize();

    size_t icon_cap = wcslen(exe) + 8;
    size_t cmd_cap = wcslen(uninst) + 64;
    wchar_t *icon = (wchar_t *)malloc(icon_cap * sizeof(wchar_t));
    wchar_t *ucmd = (wchar_t *)malloc(cmd_cap * sizeof(wchar_t));
    wchar_t *qcmd = (wchar_t *)malloc(cmd_cap * sizeof(wchar_t));
    if (icon && ucmd && qcmd) {
        _snwprintf_s(icon, icon_cap, _TRUNCATE, L"%ls,0", exe);
        _snwprintf_s(ucmd, cmd_cap, _TRUNCATE, L"\"%ls\" --uninstall", uninst);
        _snwprintf_s(qcmd, cmd_cap, _TRUNCATE, L"\"%ls\" --uninstall --silent", uninst);

        HKEY k = NULL;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, MARROW_UNINSTALL_KEY, 0, NULL, 0,
                            KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
            if (!reg_set_sz(k, L"DisplayName", L"Marrow Launcher") ||
                !reg_set_sz(k, L"DisplayVersion", wver) ||
                !reg_set_sz(k, L"Publisher", L"MarrowMC") ||
                !reg_set_sz(k, L"DisplayIcon", icon) ||
                !reg_set_sz(k, L"InstallLocation", wdir) ||
                !reg_set_sz(k, L"UninstallString", ucmd) ||
                !reg_set_sz(k, L"QuietUninstallString", qcmd) ||
                !reg_set_sz(k, L"URLInfoAbout", L"https://marrowmc.com") ||
                !reg_set_dword(k, L"EstimatedSize", (DWORD)size_kb) ||
                !reg_set_dword(k, L"NoModify", 1) ||
                !reg_set_dword(k, L"NoRepair", 1)) {
                ok = 0;
            }
            RegCloseKey(k);
        } else {
            ok = 0;
        }
    } else {
        ok = 0;
    }
    free(icon);
    free(ucmd);
    free(qcmd);

    // Match launcher/site_links.blood exactly: skip paths containing '%' or '"'.
    if (!wcschr(exe, L'%') && !wcschr(exe, L'"')) {
        size_t scap = wcslen(exe) + 32;
        wchar_t *scmd = (wchar_t *)malloc(scap * sizeof(wchar_t));
        if (scmd) {
            _snwprintf_s(scmd, scap, _TRUNCATE, L"\"%ls\" -- \"%%1\"", exe);
            HKEY sk = NULL;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, MARROW_SCHEME_KEY, 0, NULL, 0,
                                KEY_WRITE, NULL, &sk, NULL) == ERROR_SUCCESS) {
                reg_set_sz(sk, NULL, L"URL:Marrow");
                reg_set_sz(sk, L"URL Protocol", L"");
                RegCloseKey(sk);
            }
            HKEY ck = NULL;
            if (RegCreateKeyExW(HKEY_CURRENT_USER, MARROW_SCHEME_CMD, 0, NULL, 0,
                                KEY_WRITE, NULL, &ck, NULL) == ERROR_SUCCESS) {
                reg_set_sz(ck, NULL, scmd);
                RegCloseKey(ck);
            }
            free(scmd);
        }
    }

    free(wdir);
    free(wver);
    free(exe);
    free(uninst);
    return ok ? 1u : 0u;
}

void marrow_setup_unregister(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir) return;
    norm_slashes(wdir);
    wchar_t *exe = wjoin(wdir, L"Marrow.exe");
    if (!exe) {
        free(wdir);
        return;
    }

    // Drop the registry entries before COM initialization so the uninstall key clears
    // immediately after the install directory is removed.
    wchar_t *loc = reg_get_sz(HKEY_CURRENT_USER, MARROW_UNINSTALL_KEY, L"InstallLocation");
    if (loc) {
        if (same_path_w(loc, wdir)) {
            RegDeleteTreeW(HKEY_CURRENT_USER, MARROW_UNINSTALL_KEY);
        }
        free(loc);
    }

    wchar_t *scmd = reg_get_sz(HKEY_CURRENT_USER, MARROW_SCHEME_CMD, NULL);
    if (scmd) {
        size_t pcap = wcslen(exe) + 8;
        wchar_t *prefix = (wchar_t *)malloc(pcap * sizeof(wchar_t));
        if (prefix) {
            _snwprintf_s(prefix, pcap, _TRUNCATE, L"\"%ls\"", exe);
            size_t plen = wcslen(prefix);
            if (wprefix_ci(scmd, prefix, plen) && (scmd[plen] == L'\0' || scmd[plen] == L' ')) {
                RegDeleteTreeW(HKEY_CURRENT_USER, MARROW_SCHEME_KEY);
            }
            free(prefix);
        }
        free(scmd);
    }

    HRESULT com_hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int need_uninit = (com_hr == S_OK || com_hr == S_FALSE);

    wchar_t *programs = get_known_folder_w(&FOLDERID_Programs);
    if (programs) {
        wchar_t *lnk = wjoin(programs, MARROW_LNK_NAME);
        if (lnk) {
            remove_shortcut_if_target_w(lnk, exe);
            free(lnk);
        }
        free(programs);
    }

    wchar_t *desktop = get_known_folder_w(&FOLDERID_Desktop);
    if (desktop) {
        wchar_t *lnk = wjoin(desktop, MARROW_LNK_NAME);
        if (lnk) {
            remove_shortcut_if_target_w(lnk, exe);
            free(lnk);
        }
        free(desktop);
    }

    if (need_uninit) CoUninitialize();

    free(exe);
    free(wdir);
}

uint32_t marrow_setup_launch(const uint8_t *exe, size_t exe_len, const uint8_t *cwd, size_t cwd_len) {
    wchar_t *wexe = utf8_to_wide(exe, exe_len);
    wchar_t *wcwd = utf8_to_wide(cwd, cwd_len);
    if (!wexe || !wcwd) {
        free(wexe);
        free(wcwd);
        return 0;
    }
    size_t ccap = wcslen(wexe) + 4;
    wchar_t *cmd = (wchar_t *)malloc(ccap * sizeof(wchar_t));
    if (!cmd) {
        free(wexe);
        free(wcwd);
        return 0;
    }
    _snwprintf_s(cmd, ccap, _TRUNCATE, L"\"%ls\"", wexe);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    BOOL ok = CreateProcessW(wexe, cmd, NULL, NULL, FALSE,
                             DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
                             NULL, wcwd, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    free(cmd);
    free(wexe);
    free(wcwd);
    return ok ? 1u : 0u;
}

static int copy_file_exclusive_w(const wchar_t *src, const wchar_t *dst) {
    HANDLE in = CreateFileW(src, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (in == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(in, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        CloseHandle(in);
        return 0;
    }
    HANDLE out = CreateFileW(dst, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (out == INVALID_HANDLE_VALUE) {
        CloseHandle(in);
        return 0;
    }
    uint8_t *buf = (uint8_t *)malloc(65536);
    if (!buf) {
        CloseHandle(in);
        CloseHandle(out);
        DeleteFileW(dst);
        return 0;
    }
    int ok = 1;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(in, buf, 65536, &got, NULL)) { ok = 0; break; }
        if (got == 0) break;
        DWORD off = 0;
        while (off < got) {
            DWORD wrote = 0;
            if (!WriteFile(out, buf + off, got - off, &wrote, NULL) || wrote == 0) { ok = 0; break; }
            off += wrote;
        }
        if (!ok) break;
    }
    free(buf);
    if (ok && !FlushFileBuffers(out)) ok = 0;
    CloseHandle(in);
    CloseHandle(out);
    if (!ok) DeleteFileW(dst);
    return ok;
}

uint32_t marrow_setup_spawn_uninstall_finish(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    wchar_t *self = get_self_path_w();
    wchar_t *temp = get_temp_dir_w();
    if (!wdir || !self || !temp) {
        free(wdir); free(self); free(temp);
        return 0;
    }
    norm_slashes(wdir);
    size_t wdir_len = wcslen(wdir);
    if (wdir_len == 0 || wdir[wdir_len - 1] == L'\\' || wcschr(wdir, L'"')) {
        free(wdir); free(self); free(temp);
        return 0;
    }
    DWORD pid = GetCurrentProcessId();

    wchar_t *hdir = NULL;
    for (int attempt = 0; attempt < 8; attempt++) {
        uint8_t rnd[8] = { 0 };
        if (BCryptGenRandom(NULL, rnd, sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
            break;
        }
        wchar_t leaf[96];
        _snwprintf_s(leaf, 96, _TRUNCATE,
                     L"%ls%lu-%02x%02x%02x%02x%02x%02x%02x%02x",
                     MARROW_TEMP_PREFIX, (unsigned long)pid,
                     rnd[0], rnd[1], rnd[2], rnd[3], rnd[4], rnd[5], rnd[6], rnd[7]);
        wchar_t *cand = wjoin(temp, leaf);
        if (!cand) break;
        if (CreateDirectoryW(cand, NULL)) {
            hdir = cand;
            break;
        }
        free(cand);
    }
    free(temp);
    if (!hdir) {
        free(wdir); free(self);
        return 0;
    }

    wchar_t *hexe = wjoin(hdir, L"Uninstall.exe");
    if (!hexe || !copy_file_exclusive_w(self, hexe)) {
        free(hexe);
        RemoveDirectoryW(hdir);
        free(hdir); free(wdir); free(self);
        return 0;
    }
    free(self);

    size_t ccap = wcslen(hexe) + wcslen(wdir) + 96;
    wchar_t *cmd = (wchar_t *)malloc(ccap * sizeof(wchar_t));
    if (!cmd) {
        DeleteFileW(hexe);
        RemoveDirectoryW(hdir);
        free(hexe); free(hdir); free(wdir);
        return 0;
    }
    _snwprintf_s(cmd, ccap, _TRUNCATE,
                 L"\"%ls\" --uninstall-finish \"%ls\" --wait %lu",
                 hexe, wdir, (unsigned long)pid);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    BOOL ok = CreateProcessW(hexe, cmd, NULL, NULL, FALSE,
                             DETACHED_PROCESS | CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP,
                             NULL, hdir, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        DeleteFileW(hexe);
        RemoveDirectoryW(hdir);
    }
    free(cmd);
    free(hexe);
    free(hdir);
    free(wdir);
    return ok ? 1u : 0u;
}

static int pid_is_gone(DWORD pid) {
    if (pid == 0) return 0;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return GetLastError() == ERROR_INVALID_PARAMETER;
    DWORD r = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return r == WAIT_OBJECT_0;
}

void marrow_setup_sweep_temp_helpers(void) {
    wchar_t *temp = get_temp_dir_w();
    wchar_t *self = get_self_path_w();
    if (!temp) {
        free(self);
        return;
    }
    wchar_t *pat = wjoin(temp, L"marrow-uninst-*");
    if (!pat) {
        free(temp); free(self);
        return;
    }
    DWORD self_pid = GetCurrentProcessId();
    size_t plen = wcslen(MARROW_TEMP_PREFIX);
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    free(pat);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (!wprefix_ci(fd.cFileName, MARROW_TEMP_PREFIX, plen)) continue;
            const wchar_t *rest = fd.cFileName + plen;
            wchar_t *end = NULL;
            unsigned long pid = wcstoul(rest, &end, 10);
            if (pid == 0 || !end || *end != L'-' || (DWORD)pid == self_pid) continue;
            const wchar_t *hex = end + 1;
            size_t hlen = wcslen(hex);
            if (hlen != 16) continue;
            int valid_hex = 1;
            for (size_t i = 0; i < hlen; i++) {
                wchar_t c = hex[i];
                if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) {
                    valid_hex = 0;
                    break;
                }
            }
            if (!valid_hex || !pid_is_gone((DWORD)pid)) continue;
            wchar_t *entry = wjoin(temp, fd.cFileName);
            if (!entry) continue;
            if (self && is_inside_w(self, entry)) {
                free(entry);
                continue;
            }
            wchar_t *exe = wjoin(entry, L"Uninstall.exe");
            if (exe) {
                DWORD ea = GetFileAttributesW(exe);
                if (ea != INVALID_FILE_ATTRIBUTES &&
                    !(ea & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
                    DeleteFileW(exe);
                }
                free(exe);
            }
            RemoveDirectoryW(entry);
            free(entry);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    free(temp);
    free(self);
}

// ---------------------------------------------------------------------------
// Native Windows 11 TaskDialogIndirect UI
// ---------------------------------------------------------------------------

enum {
    BTN_INSTALL = 100,
    BTN_CLOSE_AND_INSTALL = 101,
    BTN_LAUNCH = 102,
    BTN_UNINSTALL = 103
};

typedef enum {
    STAGE_WELCOME = 0,
    STAGE_RUNNING = 1,
    STAGE_INSTALLING = 2,
    STAGE_DONE = 3,
    STAGE_FAILED = 4
} WizardStage;

typedef struct {
    CRITICAL_SECTION lock;
    HANDLE start_event;
    HANDLE thread;
    HINSTANCE hinst;
    HICON icon_big;
    HICON icon_small;

    wchar_t *dir;
    wchar_t *welcome_content;
    wchar_t *welcome_footer;
    wchar_t *err_text;

    int is_update;
    int desktop;
    int cancelled;
    int started;
    int result_ready;
    int result_ok;
    int launch;
    WizardStage stage;

    TASKDIALOG_BUTTON btn_welcome[1];
    TASKDIALOG_BUTTON btn_running[1];
    TASKDIALOG_BUTTON btn_done[1];

    TASKDIALOGCONFIG cfg_welcome;
    TASKDIALOGCONFIG cfg_running;
    TASKDIALOGCONFIG cfg_installing;
    TASKDIALOGCONFIG cfg_done;
    TASKDIALOGCONFIG cfg_failed;
} Wizard;

static Wizard *g_wizard = NULL;

static void apply_window_icons(HWND hwnd, HINSTANCE hinst, HICON *big, HICON *icon_sm) {
    if (!*big) {
        *big = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    }
    if (!*icon_sm) {
        *icon_sm = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                     GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    }
    if (*big) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)*big);
    if (*icon_sm) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)*icon_sm);
}

typedef HRESULT (WINAPI *TaskDialogIndirectFn)(const TASKDIALOGCONFIG *, int *, int *, BOOL *);

static void init_common_controls_once(void) {
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&icc);
}

// Resolve TaskDialogIndirect from the already-loaded, manifest-selected comctl32.dll (v6 in
// stamped setup/uninstall binaries) so unmanifested `blood test` binaries still start cleanly.
static HRESULT call_task_dialog(const TASKDIALOGCONFIG *cfg, int *btn, int *radio, BOOL *verified) {
    init_common_controls_once();
    HMODULE mod = GetModuleHandleW(L"comctl32.dll");
    if (!mod) return E_FAIL;
    TaskDialogIndirectFn fn = (TaskDialogIndirectFn)(void *)GetProcAddress(mod, "TaskDialogIndirect");
    if (!fn) return E_NOTIMPL;
    return fn(cfg, btn, radio, verified);
}

static HRESULT CALLBACK wizard_cb(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LONG_PTR data) {
    (void)lp;
    Wizard *w = (Wizard *)data;
    if (!w) return S_OK;

    switch (msg) {
        case TDN_CREATED:
            apply_window_icons(hwnd, w->hinst, &w->icon_big, &w->icon_small);
            if (w->stage == STAGE_INSTALLING) {
                SendMessageW(hwnd, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 0);
                SendMessageW(hwnd, TDM_ENABLE_BUTTON, IDCANCEL, FALSE);
                if (!w->started) {
                    w->started = 1;
                    SetEvent(w->start_event);
                }
            }
            break;
        case TDN_VERIFICATION_CLICKED:
            if (w->stage == STAGE_WELCOME) {
                w->desktop = (wp != 0) ? 1 : 0;
            }
            break;
        case TDN_BUTTON_CLICKED:
            if (w->stage == STAGE_WELCOME && (int)wp == BTN_INSTALL) {
                DWORD pids[4];
                if (find_running_pids_w(w->dir, pids, 4) > 0) {
                    w->stage = STAGE_RUNNING;
                    SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, (LPARAM)&w->cfg_running);
                } else {
                    w->stage = STAGE_INSTALLING;
                    SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, (LPARAM)&w->cfg_installing);
                }
                return S_FALSE;
            }
            if (w->stage == STAGE_RUNNING && (int)wp == BTN_CLOSE_AND_INSTALL) {
                w->stage = STAGE_INSTALLING;
                SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, (LPARAM)&w->cfg_installing);
                return S_FALSE;
            }
            if (w->stage == STAGE_INSTALLING) {
                return S_FALSE;
            }
            if (w->stage == STAGE_DONE && (int)wp == BTN_LAUNCH) {
                w->launch = 1;
            }
            break;
        case TDN_NAVIGATED:
            if (w->stage == STAGE_INSTALLING) {
                SendMessageW(hwnd, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 0);
                SendMessageW(hwnd, TDM_ENABLE_BUTTON, IDCANCEL, FALSE);
                if (!w->started) {
                    w->started = 1;
                    SetEvent(w->start_event);
                }
            }
            break;
        case TDN_TIMER:
            if (w->stage == STAGE_INSTALLING) {
                int ready = 0, ok = 0;
                EnterCriticalSection(&w->lock);
                ready = w->result_ready;
                ok = w->result_ok;
                if (ready) {
                    w->result_ready = 0;
                    if (!ok) {
                        w->cfg_failed.pszContent = w->err_text ? w->err_text : L"Installation failed.";
                    }
                }
                LeaveCriticalSection(&w->lock);
                if (ready) {
                    if (ok) {
                        w->stage = STAGE_DONE;
                        SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, (LPARAM)&w->cfg_done);
                    } else {
                        w->stage = STAGE_FAILED;
                        SendMessageW(hwnd, TDM_NAVIGATE_PAGE, 0, (LPARAM)&w->cfg_failed);
                    }
                }
            }
            break;
        default:
            break;
    }
    return S_OK;
}

static void base_cfg(TASKDIALOGCONFIG *c, Wizard *w, int is_error) {
    ZeroMemory(c, sizeof(*c));
    c->cbSize = sizeof(*c);
    c->hInstance = w->hinst;
    c->pszWindowTitle = L"Marrow Launcher";
    c->pszMainIcon = is_error ? TD_ERROR_ICON : MAKEINTRESOURCEW(1);
    c->pfCallback = wizard_cb;
    c->lpCallbackData = (LONG_PTR)w;
}

static DWORD WINAPI wizard_thread(LPVOID param) {
    Wizard *w = (Wizard *)param;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    init_common_controls_once();

    int button = 0;
    BOOL verified = FALSE;
    const TASKDIALOGCONFIG *first = &w->cfg_welcome;
    if (w->stage == STAGE_RUNNING) first = &w->cfg_running;
    else if (w->stage == STAGE_INSTALLING) first = &w->cfg_installing;
    call_task_dialog(first, &button, NULL, &verified);

    if (!w->started) {
        w->cancelled = 1;
        SetEvent(w->start_event);
    }
    if (hr == S_OK || hr == S_FALSE) CoUninitialize();
    return 0;
}

static void free_wizard(Wizard *w) {
    if (!w) return;
    if (w->thread) CloseHandle(w->thread);
    if (w->start_event) CloseHandle(w->start_event);
    if (w->icon_big) DestroyIcon(w->icon_big);
    if (w->icon_small) DestroyIcon(w->icon_small);
    DeleteCriticalSection(&w->lock);
    free(w->dir);
    free(w->welcome_content);
    free(w->welcome_footer);
    free(w->err_text);
    free(w);
}

// ---------------------------------------------------------------------------
// Native Windows 11 Welcome Dialog with Drive & Folder Picker
// ---------------------------------------------------------------------------

enum {
    IDW_TITLE = 200,
    IDW_SUBTITLE = 201,
    IDW_DRIVE_LBL = 202,
    IDW_DRIVE = 203,
    IDW_DIR_LBL = 204,
    IDW_DIR = 205,
    IDW_BROWSE = 206,
    IDW_STATUS = 207,
    IDW_DESKTOP = 208,
    IDW_INSTALL = 209,
    IDW_CANCEL = 210,
    IDW_ICON = 211
};

typedef struct {
    wchar_t letter;
    uint64_t free_bytes;
} DriveItem;

typedef struct {
    HINSTANCE hinst;
    UINT dpi;
    HFONT font_title;
    HFONT font_body;
    HFONT font_label;
    HBRUSH br_white;
    HBRUSH br_footer;
    HICON icon_big;
    HICON icon_small;
    HICON icon_header;

    HWND hwnd;
    HWND ctl_title;
    HWND ctl_drive;
    HWND ctl_dir;
    HWND ctl_browse;
    HWND ctl_status;
    HWND ctl_desktop;
    HWND ctl_install;

    wchar_t *ver;
    wchar_t *def_install;
    wchar_t *def_data;
    wchar_t *explicit_data;
    wchar_t *exact_nl;
    wchar_t *trees_nl;
    wchar_t *chosen_dir;

    DriveItem drives[26];
    int drive_count;
    int desktop;
    int accepted;
    int valid;
    int is_update;
    int syncing;
} WelcomeDlg;

static int scale_px(int px, UINT dpi) {
    return MulDiv(px, (int)dpi, 96);
}

static wchar_t ascii_upper_w(wchar_t c) {
    return (c >= L'a' && c <= L'z') ? (wchar_t)(c - 32) : c;
}

static void format_bytes_w(uint64_t bytes, wchar_t *out, size_t cap) {
    const double gb = 1024.0 * 1024.0 * 1024.0;
    const double mb = 1024.0 * 1024.0;
    if ((double)bytes >= gb) {
        _snwprintf_s(out, cap, _TRUNCATE, L"%.1f GB", (double)bytes / gb);
    } else if ((double)bytes >= mb) {
        _snwprintf_s(out, cap, _TRUNCATE, L"%.0f MB", (double)bytes / mb);
    } else {
        _snwprintf_s(out, cap, _TRUNCATE, L"%llu KB", (unsigned long long)((bytes + 1023u) / 1024u));
    }
}

static int drive_free_bytes_w(wchar_t letter, uint64_t *out_free) {
    wchar_t root[4] = { ascii_upper_w(letter), L':', L'\\', L'\0' };
    UINT prev = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    ULARGE_INTEGER avail;
    avail.QuadPart = 0;
    BOOL ok = GetDiskFreeSpaceExW(root, &avail, NULL, NULL);
    SetErrorMode(prev);
    if (!ok) return 0;
    if (out_free) *out_free = (uint64_t)avail.QuadPart;
    return 1;
}

static int is_valid_local_dir_w(const wchar_t *raw, wchar_t *norm_out, size_t norm_cap) {
    if (!raw) return 0;
    while (*raw == L' ' || *raw == L'\t') raw++;
    size_t len = wcslen(raw);
    while (len > 0 && (raw[len - 1] == L' ' || raw[len - 1] == L'\t')) len--;
    if (len == 0 || len + 2 >= norm_cap) return 0;
    wmemcpy(norm_out, raw, len);
    norm_out[len] = L'\0';
    norm_slashes(norm_out);
    len = wcslen(norm_out);
    if (len == 2 && ((norm_out[0] >= L'A' && norm_out[0] <= L'Z') || (norm_out[0] >= L'a' && norm_out[0] <= L'z')) && norm_out[1] == L':') {
        norm_out[2] = L'\\';
        norm_out[3] = L'\0';
        len = 3;
    }
    if (len < 3 || len > MARROW_DIR_LEN_MAX) return 0;
    if (!is_drive_path_w(norm_out)) return 0;
    for (size_t i = 0; i < len; i++) {
        wchar_t c = norm_out[i];
        if (c < 0x20 || c == 0x7f) return 0;
        if (i > 1 && c == L':') return 0;
        if (c == L'"' || c == L'*' || c == L'<' || c == L'>' || c == L'?' || c == L'|') return 0;
    }
    if (len == 3) return 1;
    const wchar_t *p = norm_out + 3;
    while (*p) {
        const wchar_t *seg = p;
        while (*p && *p != L'\\') p++;
        size_t slen = (size_t)(p - seg);
        if (slen == 0) return 0;
        if ((slen == 1 && seg[0] == L'.') || (slen == 2 && seg[0] == L'.' && seg[1] == L'.')) return 0;
        if (seg[slen - 1] == L'.' || seg[slen - 1] == L' ') return 0;
        if (*p == L'\\') p++;
    }
    return 1;
}

static int path_in_nl_list(const wchar_t *dir, const wchar_t *nl_list, int both_ways) {
    if (!dir || !nl_list || !nl_list[0]) return 0;
    const wchar_t *p = nl_list;
    while (*p) {
        const wchar_t *start = p;
        while (*p && *p != L'\n') p++;
        size_t len = (size_t)(p - start);
        if (len > 0) {
            wchar_t *item = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
            if (item) {
                wmemcpy(item, start, len);
                item[len] = L'\0';
                int hit = is_inside_w(item, dir) || (both_ways && is_inside_w(dir, item));
                free(item);
                if (hit) return 1;
            }
        }
        if (*p == L'\n') p++;
    }
    return 0;
}

static int has_valid_marker_w(const wchar_t *dir) {
    wchar_t *marker = wjoin(dir, L".marrow-installed");
    if (!marker) return 0;
    DWORD attr = GetFileAttributesW(marker);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        free(marker);
        return 0;
    }
    HANDLE f = CreateFileW(marker, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    free(marker);
    if (f == INVALID_HANDLE_VALUE) return 0;
    char buf[128];
    DWORD got = 0;
    int ok = 0;
    if (ReadFile(f, buf, (DWORD)(sizeof(buf) - 1), &got, NULL)) {
        buf[got] = '\0';
        size_t a = 0;
        while (a < got && (buf[a] == ' ' || buf[a] == '\t' || buf[a] == '\r' || buf[a] == '\n')) a++;
        size_t b = got;
        while (b > a && (buf[b - 1] == ' ' || buf[b - 1] == '\t' || buf[b - 1] == '\r' || buf[b - 1] == '\n')) b--;
        if (b - a == 15 && memcmp(buf + a, "marrow-launcher", 15) == 0) ok = 1;
    }
    CloseHandle(f);
    return ok;
}

static wchar_t *read_existing_home_w(const wchar_t *dir) {
    wchar_t *hf = wjoin(dir, L".marrow-home");
    if (!hf) return NULL;
    DWORD attr = GetFileAttributesW(hf);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        free(hf);
        return NULL;
    }
    HANDLE f = CreateFileW(hf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    free(hf);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    uint8_t buf[1024];
    DWORD got = 0;
    wchar_t *out = NULL;
    if (ReadFile(f, buf, (DWORD)sizeof(buf), &got, NULL) && got > 0) {
        size_t a = 0;
        while (a < got && (buf[a] == ' ' || buf[a] == '\t' || buf[a] == '\r' || buf[a] == '\n')) a++;
        size_t b = got;
        while (b > a && (buf[b - 1] == ' ' || buf[b - 1] == '\t' || buf[b - 1] == '\r' || buf[b - 1] == '\n')) b--;
        if (b > a) {
            wchar_t *w = utf8_to_wide(buf + a, b - a);
            if (w) {
                wchar_t norm[512];
                if (is_valid_local_dir_w(w, norm, 512) && wcslen(norm) > 3) {
                    out = wdup(norm);
                }
                free(w);
            }
        }
    }
    CloseHandle(f);
    return out;
}

static int dir_is_empty_w(const wchar_t *dir) {
    wchar_t *pat = wjoin(dir, L"*");
    if (!pat) return 0;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW(pat, &fd);
    free(pat);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    int empty = 1;
    do {
        if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
            empty = 0;
            break;
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return empty;
}

static void populate_drives(WelcomeDlg *d, wchar_t init_letter) {
    DWORD mask = GetLogicalDrives();
    UINT prev = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    d->drive_count = 0;
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t letter = (wchar_t)(L'A' + i);
        wchar_t root[4] = { letter, L':', L'\\', L'\0' };
        UINT dtype = GetDriveTypeW(root);
        if (dtype != DRIVE_FIXED && ascii_upper_w(init_letter) != letter) continue;
        ULARGE_INTEGER avail;
        avail.QuadPart = 0;
        if (!GetDiskFreeSpaceExW(root, &avail, NULL, NULL)) continue;
        wchar_t vol[64] = { 0 };
        GetVolumeInformationW(root, vol, 64, NULL, NULL, NULL, NULL, 0);
        wchar_t free_str[32];
        format_bytes_w((uint64_t)avail.QuadPart, free_str, 32);
        wchar_t label[160];
        if (vol[0]) {
            _snwprintf_s(label, 160, _TRUNCATE, L"%lc:\\  %ls  (%ls free)", letter, vol, free_str);
        } else {
            _snwprintf_s(label, 160, _TRUNCATE, L"%lc:\\  (%ls free)", letter, free_str);
        }
        SendMessageW(d->ctl_drive, CB_ADDSTRING, 0, (LPARAM)label);
        d->drives[d->drive_count].letter = letter;
        d->drives[d->drive_count].free_bytes = (uint64_t)avail.QuadPart;
        d->drive_count++;
    }
    SetErrorMode(prev);
}

static void sync_drive_combo(WelcomeDlg *d, wchar_t letter) {
    wchar_t up = ascii_upper_w(letter);
    int found = -1;
    for (int i = 0; i < d->drive_count; i++) {
        if (d->drives[i].letter == up) {
            found = i;
            break;
        }
    }
    d->syncing = 1;
    SendMessageW(d->ctl_drive, CB_SETCURSEL, (WPARAM)found, 0);
    d->syncing = 0;
}

static void validate_welcome(WelcomeDlg *d) {
    wchar_t raw[512] = { 0 };
    GetWindowTextW(d->ctl_dir, raw, 512);

    wchar_t norm[512] = { 0 };
    wchar_t msg[640] = { 0 };
    int ok = 0;
    int is_upd = 0;

    if (!is_valid_local_dir_w(raw, norm, 512)) {
        _snwprintf_s(msg, 640, _TRUNCATE, L"Enter a full local folder path, such as D:\\Marrow.");
    } else if (wcslen(norm) == 3) {
        _snwprintf_s(msg, 640, _TRUNCATE, L"Cannot install directly into a drive root. Choose a folder such as %lc:\\Marrow.", ascii_upper_w(norm[0]));
        sync_drive_combo(d, norm[0]);
    } else {
        sync_drive_combo(d, norm[0]);
        uint64_t free_b = 0;
        if (!drive_free_bytes_w(norm[0], &free_b)) {
            _snwprintf_s(msg, 640, _TRUNCATE, L"Drive %lc:\\ is not available.", ascii_upper_w(norm[0]));
        } else {
            DWORD attr = GetFileAttributesW(norm);
            int is_rep = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT));
            wchar_t *canon = is_rep ? NULL : resolve_full_path_w(norm);
            if (is_rep || !canon) {
                _snwprintf_s(msg, 640, _TRUNCATE, L"Refusing to install into a symbolic link, junction, or inaccessible path.");
            } else if (path_in_nl_list(canon, d->exact_nl, 0) || path_in_nl_list(canon, d->trees_nl, 1)) {
                _snwprintf_s(msg, 640, _TRUNCATE, L"That is a protected folder. Choose another folder.");
            } else if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                _snwprintf_s(msg, 640, _TRUNCATE, L"That path is an existing file. Choose a folder.");
            } else {
                int marker = (attr != INVALID_FILE_ATTRIBUTES) ? has_valid_marker_w(canon) : 0;
                if (attr != INVALID_FILE_ATTRIBUTES && !marker && !dir_is_empty_w(canon)) {
                    _snwprintf_s(msg, 640, _TRUNCATE, L"That folder already contains other files. Choose an empty folder or an existing Marrow install.");
                } else {
                    is_upd = marker;
                    wchar_t *existing_home = marker ? read_existing_home_w(canon) : NULL;
                    wchar_t data_path[512] = { 0 };
                    if (d->explicit_data && d->explicit_data[0]) {
                        wcsncpy_s(data_path, 512, d->explicit_data, _TRUNCATE);
                    } else if (existing_home) {
                        wcsncpy_s(data_path, 512, existing_home, _TRUNCATE);
                    } else if (d->def_data && d->def_data[0] && (marker || ascii_upper_w(canon[0]) == ascii_upper_w(d->def_data[0]))) {
                        // An install without a pointer keeps its files in the default folder.
                        wcsncpy_s(data_path, 512, d->def_data, _TRUNCATE);
                    } else {
                        _snwprintf_s(data_path, 512, _TRUNCATE, L"%ls Data", canon);
                    }
                    free(existing_home);

                    if (wcslen(data_path) > MARROW_DIR_LEN_MAX || is_inside_w(data_path, canon) || is_inside_w(canon, data_path)) {
                        _snwprintf_s(msg, 640, _TRUNCATE, L"That folder path is too long or overlaps Marrow's data folder.");
                    } else {
                        uint64_t data_free = 0;
                        int has_data_free = 0;
                        if (is_drive_path_w(data_path)) {
                            has_data_free = drive_free_bytes_w(data_path[0], &data_free);
                        }
                        if (has_data_free) {
                            wchar_t free_str[32];
                            format_bytes_w(data_free, free_str, 32);
                            _snwprintf_s(msg, 640, _TRUNCATE, L"Game files and downloads: %ls (%ls free)", data_path, free_str);
                        } else {
                            _snwprintf_s(msg, 640, _TRUNCATE, L"Game files and downloads: %ls", data_path);
                        }
                        ok = 1;
                    }
                }
            }
            free(canon);
        }
    }

    d->valid = ok;
    d->is_update = is_upd;
    SetWindowTextW(d->ctl_title, is_upd ? L"Update Marrow Launcher" : L"Install Marrow Launcher");
    SetWindowTextW(d->ctl_install, is_upd ? L"Update" : L"Install");
    SetWindowTextW(d->ctl_status, msg);
    EnableWindow(d->ctl_install, ok ? TRUE : FALSE);
    InvalidateRect(d->ctl_status, NULL, TRUE);
}

static void browse_for_install_dir(WelcomeDlg *d) {
    IFileOpenDialog *dlg = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg);
    if (FAILED(hr) || !dlg) return;

    DWORD opts = 0;
    if (SUCCEEDED(IFileOpenDialog_GetOptions(dlg, &opts))) {
        IFileOpenDialog_SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_NODEREFERENCELINKS);
    }
    IFileOpenDialog_SetTitle(dlg, L"Choose where to install Marrow Launcher");
    IFileOpenDialog_SetOkButtonLabel(dlg, L"Select Folder");

    // Pre-navigate to the current folder or its deepest existing ancestor.
    wchar_t cur[512] = { 0 };
    GetWindowTextW(d->ctl_dir, cur, 512);
    norm_slashes(cur);
    wchar_t probe[512];
    wcsncpy_s(probe, 512, cur, _TRUNCATE);
    while (wcslen(probe) >= 3) {
        DWORD a = GetFileAttributesW(probe);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
            IShellItem *init_item = NULL;
            if (SUCCEEDED(SHCreateItemFromParsingName(probe, NULL, &IID_IShellItem, (void **)&init_item)) && init_item) {
                IFileOpenDialog_SetFolder(dlg, init_item);
                IShellItem_Release(init_item);
            }
            break;
        }
        if (wcslen(probe) <= 3) break;
        size_t n = wcslen(probe);
        while (n > 3 && probe[n - 1] != L'\\') n--;
        if (n > 3) n--;
        probe[n] = L'\0';
    }

    if (SUCCEEDED(IFileOpenDialog_Show(dlg, d->hwnd))) {
        IShellItem *item = NULL;
        if (SUCCEEDED(IFileOpenDialog_GetResult(dlg, &item)) && item) {
            PWSTR raw = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &raw)) && raw) {
                wchar_t picked[512];
                wcsncpy_s(picked, 512, raw, _TRUNCATE);
                CoTaskMemFree(raw);
                norm_slashes(picked);
                // If user picked a drive root or a non-empty folder that is not an existing Marrow
                // install (such as D:\Games), install into a `Marrow` subfolder automatically.
                int append_marrow = 0;
                if (wcslen(picked) == 3 && is_drive_path_w(picked)) {
                    append_marrow = 1;
                } else if (!has_valid_marker_w(picked) && !dir_is_empty_w(picked)) {
                    const wchar_t *leaf = wcsrchr(picked, L'\\');
                    leaf = leaf ? leaf + 1 : picked;
                    if (!weq_ci(leaf, L"Marrow")) append_marrow = 1;
                }
                if (append_marrow) {
                    wchar_t *joined = wjoin(picked, L"Marrow");
                    if (joined) {
                        SetWindowTextW(d->ctl_dir, joined);
                        free(joined);
                    }
                } else {
                    SetWindowTextW(d->ctl_dir, picked);
                }
                validate_welcome(d);
            }
            IShellItem_Release(item);
        }
    }
    IFileOpenDialog_Release(dlg);
}

static void welcome_apply_dpi(WelcomeDlg *d, UINT dpi) {
    if (!d || !d->hwnd) return;
    if (dpi < 96) dpi = 96;
    d->dpi = dpi;

    NONCLIENTMETRICSW ncm;
    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi);
    LOGFONTW lf_body = ncm.lfMessageFont;
    lf_body.lfHeight = -MulDiv(9, (int)dpi, 72);
    lf_body.lfWeight = FW_NORMAL;
    HFONT new_body = CreateFontIndirectW(&lf_body);

    LOGFONTW lf_label = lf_body;
    lf_label.lfWeight = FW_SEMIBOLD;
    HFONT new_label = CreateFontIndirectW(&lf_label);

    LOGFONTW lf_title = lf_body;
    lf_title.lfHeight = -MulDiv(14, (int)dpi, 72);
    lf_title.lfWeight = FW_SEMIBOLD;
    HFONT new_title = CreateFontIndirectW(&lf_title);

    HFONT old_body = new_body ? d->font_body : NULL;
    HFONT old_label = new_label ? d->font_label : NULL;
    HFONT old_title = new_title ? d->font_title : NULL;
    if (new_body) d->font_body = new_body;
    if (new_label) d->font_label = new_label;
    if (new_title) d->font_title = new_title;

    HICON new_big = (HICON)LoadImageW(d->hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                      GetSystemMetricsForDpi(SM_CXICON, dpi),
                                      GetSystemMetricsForDpi(SM_CYICON, dpi), LR_DEFAULTCOLOR);
    HICON new_small = (HICON)LoadImageW(d->hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                        GetSystemMetricsForDpi(SM_CXSMICON, dpi),
                                        GetSystemMetricsForDpi(SM_CYSMICON, dpi), LR_DEFAULTCOLOR);
    if (new_big) {
        SendMessageW(d->hwnd, WM_SETICON, ICON_BIG, (LPARAM)new_big);
        if (d->icon_big) DestroyIcon(d->icon_big);
        d->icon_big = new_big;
    }
    if (new_small) {
        SendMessageW(d->hwnd, WM_SETICON, ICON_SMALL, (LPARAM)new_small);
        if (d->icon_small) DestroyIcon(d->icon_small);
        d->icon_small = new_small;
    }

    HICON new_header = (HICON)LoadImageW(d->hinst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                         scale_px(48, dpi), scale_px(48, dpi), LR_DEFAULTCOLOR);
    HICON old_header = NULL;
    if (new_header) {
        old_header = d->icon_header;
        d->icon_header = new_header;
        HWND ctl_icon = GetDlgItem(d->hwnd, IDW_ICON);
        if (ctl_icon) SendMessageW(ctl_icon, STM_SETICON, (WPARAM)new_header, 0);
    }

    static const struct { int id, x, y, w, h, font; } layout[] = {
        { IDW_ICON,      24,  22,  48,  48, 0 },
        { IDW_TITLE,     84,  22, 432,  28, 3 },
        { IDW_SUBTITLE,  84,  52, 432,  34, 1 },
        { IDW_DRIVE_LBL, 24, 100, 492,  18, 2 },
        { IDW_DRIVE,     24, 122, 492, 200, 1 },
        { IDW_DIR_LBL,   24, 160, 492,  18, 2 },
        { IDW_DIR,       24, 182, 396,  26, 1 },
        { IDW_BROWSE,   428, 181,  88,  28, 1 },
        { IDW_STATUS,    24, 216, 492,  36, 1 },
        { IDW_DESKTOP,   24, 260, 320,  22, 1 },
        { IDW_INSTALL,  324, 308,  92,  28, 1 },
        { IDW_CANCEL,   424, 308,  92,  28, 1 },
    };
    for (size_t i = 0; i < sizeof(layout) / sizeof(layout[0]); i++) {
        HWND ctl = GetDlgItem(d->hwnd, layout[i].id);
        if (!ctl) continue;
        HFONT f = layout[i].font == 3 ? d->font_title
                : layout[i].font == 2 ? d->font_label
                : layout[i].font == 1 ? d->font_body : NULL;
        if (f) SendMessageW(ctl, WM_SETFONT, (WPARAM)f, FALSE);
        SetWindowPos(ctl, NULL,
                     scale_px(layout[i].x, dpi), scale_px(layout[i].y, dpi),
                     scale_px(layout[i].w, dpi), scale_px(layout[i].h, dpi),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // Release old GDI handles only after every control points at the replacements.
    if (old_header) DestroyIcon(old_header);
    if (old_body) DeleteObject(old_body);
    if (old_label) DeleteObject(old_label);
    if (old_title) DeleteObject(old_title);
}

static LRESULT CALLBACK welcome_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WelcomeDlg *d = (WelcomeDlg *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_NCCREATE: {
            CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (d) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                int foot_y = scale_px(294, d->dpi);
                int div_h = scale_px(1, d->dpi);
                if (div_h < 1) div_h = 1;
                RECT top_rc = { 0, 0, rc.right, foot_y };
                RECT div_rc = { 0, foot_y, rc.right, foot_y + div_h };
                RECT bot_rc = { 0, foot_y + div_h, rc.right, rc.bottom };
                FillRect(hdc, &top_rc, d->br_white);
                HBRUSH br_div = CreateSolidBrush(RGB(223, 223, 223));
                FillRect(hdc, &div_rc, br_div);
                DeleteObject(br_div);
                FillRect(hdc, &bot_rc, d->br_footer);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            if (!d) break;
            HDC hdc = (HDC)wp;
            HWND ctl = (HWND)lp;
            SetBkMode(hdc, TRANSPARENT);
            if (ctl == d->ctl_status) {
                SetTextColor(hdc, d->valid ? RGB(85, 85, 85) : RGB(180, 35, 24));
            } else if (ctl == GetDlgItem(hwnd, IDW_SUBTITLE)) {
                SetTextColor(hdc, RGB(90, 90, 90));
            } else {
                SetTextColor(hdc, RGB(24, 24, 24));
            }
            return (LRESULT)d->br_white;
        }
        case WM_CTLCOLORBTN: {
            if (!d) break;
            HWND ctl = (HWND)lp;
            if (ctl == d->ctl_desktop) {
                SetBkMode((HDC)wp, TRANSPARENT);
                return (LRESULT)d->br_white;
            }
            break;
        }
        case WM_COMMAND: {
            if (!d) break;
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == IDW_DRIVE && code == CBN_SELCHANGE && !d->syncing) {
                int sel = (int)SendMessageW(d->ctl_drive, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < d->drive_count) {
                    wchar_t letter = d->drives[sel].letter;
                    if (d->def_install && d->def_install[0] && ascii_upper_w(d->def_install[0]) == letter) {
                        SetWindowTextW(d->ctl_dir, d->def_install);
                    } else {
                        wchar_t path[16];
                        _snwprintf_s(path, 16, _TRUNCATE, L"%lc:\\Marrow", letter);
                        SetWindowTextW(d->ctl_dir, path);
                    }
                    validate_welcome(d);
                }
                return 0;
            }
            if (id == IDW_DIR && code == EN_CHANGE && !d->syncing) {
                validate_welcome(d);
                return 0;
            }
            if (id == IDW_BROWSE && code == BN_CLICKED) {
                browse_for_install_dir(d);
                return 0;
            }
            if ((id == IDW_INSTALL || id == IDOK) && code == BN_CLICKED) {
                validate_welcome(d);
                if (d->valid) {
                    wchar_t raw[512] = { 0 };
                    GetWindowTextW(d->ctl_dir, raw, 512);
                    wchar_t norm[512] = { 0 };
                    if (is_valid_local_dir_w(raw, norm, 512)) {
                        free(d->chosen_dir);
                        d->chosen_dir = wdup(norm);
                        d->desktop = (SendMessageW(d->ctl_desktop, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
                        d->accepted = 1;
                        DestroyWindow(hwnd);
                    }
                }
                return 0;
            }
            if (id == IDW_CANCEL || id == IDCANCEL) {
                d->accepted = 0;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_DPICHANGED: {
            if (!d) break;
            UINT new_dpi = HIWORD(wp);
            if (new_dpi < 96) new_dpi = 96;
            if (new_dpi != d->dpi) {
                welcome_apply_dpi(d, new_dpi);
            }
            const RECT *suggested = (const RECT *)lp;
            if (suggested) {
                SetWindowPos(hwnd, NULL,
                             suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            RedrawWindow(hwnd, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            return 0;
        }
        case WM_CLOSE:
            if (d) d->accepted = 0;
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

uint64_t marrow_setup_welcome(const uint8_t *ver, size_t ver_len,
                              const uint8_t *init_dir, size_t init_dir_len,
                              const uint8_t *def_install, size_t def_install_len,
                              const uint8_t *def_data, size_t def_data_len,
                              const uint8_t *explicit_data, size_t explicit_data_len,
                              const uint8_t *exact_nl, size_t exact_len,
                              const uint8_t *trees_nl, size_t trees_len,
                              uint32_t desktop_default,
                              uint8_t *out_dir, size_t out_dir_cap,
                              uint32_t *out_desktop) {
    HRESULT com_hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    init_common_controls_once();

    WelcomeDlg d;
    ZeroMemory(&d, sizeof(d));
    d.hinst = GetModuleHandleW(NULL);
    d.dpi = GetDpiForSystem();
    if (d.dpi < 96) d.dpi = 96;
    d.ver = utf8_to_wide(ver, ver_len);
    wchar_t *winit = utf8_to_wide(init_dir, init_dir_len);
    d.def_install = utf8_to_wide(def_install, def_install_len);
    d.def_data = utf8_to_wide(def_data, def_data_len);
    d.explicit_data = explicit_data_len > 0 ? utf8_to_wide(explicit_data, explicit_data_len) : NULL;
    d.exact_nl = utf8_to_wide(exact_nl, exact_len);
    d.trees_nl = utf8_to_wide(trees_nl, trees_len);
    d.desktop = desktop_default ? 1 : 0;
    d.br_white = CreateSolidBrush(RGB(255, 255, 255));
    d.br_footer = CreateSolidBrush(RGB(240, 240, 240));

    if (!d.ver || !winit || !d.def_install || !d.def_data || !d.br_white || !d.br_footer) {
        goto cleanup;
    }

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = welcome_wndproc;
    wc.hInstance = d.hinst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = L"MarrowSetupWelcomeClass";
    RegisterClassExW(&wc);

    int cw = scale_px(540, d.dpi);
    int ch = scale_px(350, d.dpi);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    DWORD ex_style = WS_EX_DLGMODALFRAME;
    RECT wr = { 0, 0, cw, ch };
    AdjustWindowRectExForDpi(&wr, style, FALSE, ex_style, d.dpi);
    int ww = wr.right - wr.left;
    int wh = wr.bottom - wr.top;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int wx = wa.left + ((wa.right - wa.left) - ww) / 2;
    int wy = wa.top + ((wa.bottom - wa.top) - wh) / 2;

    d.hwnd = CreateWindowExW(ex_style, wc.lpszClassName, L"Marrow Launcher Setup",
                             style, wx, wy, ww, wh, NULL, NULL, d.hinst, &d);
    if (!d.hwnd) goto cleanup;

    welcome_apply_dpi(&d, GetDpiForWindow(d.hwnd));

    HWND ctl_icon = CreateWindowExW(0, L"STATIC", NULL, WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
                                    scale_px(24, d.dpi), scale_px(22, d.dpi),
                                    scale_px(48, d.dpi), scale_px(48, d.dpi),
                                    d.hwnd, (HMENU)(INT_PTR)IDW_ICON, d.hinst, NULL);
    if (d.icon_header) SendMessageW(ctl_icon, STM_SETICON, (WPARAM)d.icon_header, 0);

    d.ctl_title = CreateWindowExW(0, L"STATIC", L"Install Marrow Launcher", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                  scale_px(84, d.dpi), scale_px(22, d.dpi),
                                  scale_px(432, d.dpi), scale_px(28, d.dpi),
                                  d.hwnd, (HMENU)(INT_PTR)IDW_TITLE, d.hinst, NULL);
    SendMessageW(d.ctl_title, WM_SETFONT, (WPARAM)d.font_title, FALSE);

    wchar_t sub[256];
    _snwprintf_s(sub, 256, _TRUNCATE, L"Version %ls, for your Windows account only. No administrator rights needed.", d.ver);
    HWND ctl_sub = CreateWindowExW(0, L"STATIC", sub, WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   scale_px(84, d.dpi), scale_px(52, d.dpi),
                                   scale_px(432, d.dpi), scale_px(34, d.dpi),
                                   d.hwnd, (HMENU)(INT_PTR)IDW_SUBTITLE, d.hinst, NULL);
    SendMessageW(ctl_sub, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    HWND lbl_drive = CreateWindowExW(0, L"STATIC", L"Drive", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                     scale_px(24, d.dpi), scale_px(100, d.dpi),
                                     scale_px(492, d.dpi), scale_px(18, d.dpi),
                                     d.hwnd, (HMENU)(INT_PTR)IDW_DRIVE_LBL, d.hinst, NULL);
    SendMessageW(lbl_drive, WM_SETFONT, (WPARAM)d.font_label, FALSE);

    d.ctl_drive = CreateWindowExW(0, L"COMBOBOX", NULL,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                  scale_px(24, d.dpi), scale_px(122, d.dpi),
                                  scale_px(492, d.dpi), scale_px(200, d.dpi),
                                  d.hwnd, (HMENU)(INT_PTR)IDW_DRIVE, d.hinst, NULL);
    SendMessageW(d.ctl_drive, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    HWND lbl_dir = CreateWindowExW(0, L"STATIC", L"Install folder", WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   scale_px(24, d.dpi), scale_px(160, d.dpi),
                                   scale_px(492, d.dpi), scale_px(18, d.dpi),
                                   d.hwnd, (HMENU)(INT_PTR)IDW_DIR_LBL, d.hinst, NULL);
    SendMessageW(lbl_dir, WM_SETFONT, (WPARAM)d.font_label, FALSE);

    d.ctl_dir = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", winit,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                scale_px(24, d.dpi), scale_px(182, d.dpi),
                                scale_px(396, d.dpi), scale_px(26, d.dpi),
                                d.hwnd, (HMENU)(INT_PTR)IDW_DIR, d.hinst, NULL);
    SendMessageW(d.ctl_dir, WM_SETFONT, (WPARAM)d.font_body, FALSE);
    SendMessageW(d.ctl_dir, EM_SETLIMITTEXT, MARROW_DIR_LEN_MAX, 0);

    d.ctl_browse = CreateWindowExW(0, L"BUTTON", L"Browse...",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   scale_px(428, d.dpi), scale_px(181, d.dpi),
                                   scale_px(88, d.dpi), scale_px(28, d.dpi),
                                   d.hwnd, (HMENU)(INT_PTR)IDW_BROWSE, d.hinst, NULL);
    SendMessageW(d.ctl_browse, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    d.ctl_status = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                                   scale_px(24, d.dpi), scale_px(216, d.dpi),
                                   scale_px(492, d.dpi), scale_px(36, d.dpi),
                                   d.hwnd, (HMENU)(INT_PTR)IDW_STATUS, d.hinst, NULL);
    SendMessageW(d.ctl_status, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    d.ctl_desktop = CreateWindowExW(0, L"BUTTON", L"Create a desktop shortcut",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                    scale_px(24, d.dpi), scale_px(260, d.dpi),
                                    scale_px(320, d.dpi), scale_px(22, d.dpi),
                                    d.hwnd, (HMENU)(INT_PTR)IDW_DESKTOP, d.hinst, NULL);
    SendMessageW(d.ctl_desktop, WM_SETFONT, (WPARAM)d.font_body, FALSE);
    SendMessageW(d.ctl_desktop, BM_SETCHECK, d.desktop ? BST_CHECKED : BST_UNCHECKED, 0);

    d.ctl_install = CreateWindowExW(0, L"BUTTON", L"Install",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                    scale_px(324, d.dpi), scale_px(308, d.dpi),
                                    scale_px(92, d.dpi), scale_px(28, d.dpi),
                                    d.hwnd, (HMENU)(INT_PTR)IDW_INSTALL, d.hinst, NULL);
    SendMessageW(d.ctl_install, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    HWND ctl_cancel = CreateWindowExW(0, L"BUTTON", L"Cancel",
                                      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      scale_px(424, d.dpi), scale_px(308, d.dpi),
                                      scale_px(92, d.dpi), scale_px(28, d.dpi),
                                      d.hwnd, (HMENU)(INT_PTR)IDW_CANCEL, d.hinst, NULL);
    SendMessageW(ctl_cancel, WM_SETFONT, (WPARAM)d.font_body, FALSE);

    populate_drives(&d, winit[0]);
    validate_welcome(&d);

    ShowWindow(d.hwnd, SW_SHOW);
    UpdateWindow(d.hwnd);
    SetFocus(d.ctl_install);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(d.hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

cleanup:;
    uint64_t out_len = 0;
    if (d.accepted && d.chosen_dir) {
        out_len = wide_to_utf8_buf(d.chosen_dir, out_dir, out_dir_cap);
        if (out_len > out_dir_cap) out_len = 0;
        if (out_desktop) *out_desktop = d.desktop ? 1u : 0u;
    }
    if (d.font_title) DeleteObject(d.font_title);
    if (d.font_body) DeleteObject(d.font_body);
    if (d.font_label) DeleteObject(d.font_label);
    if (d.br_white) DeleteObject(d.br_white);
    if (d.br_footer) DeleteObject(d.br_footer);
    if (d.icon_big) DestroyIcon(d.icon_big);
    if (d.icon_small) DestroyIcon(d.icon_small);
    if (d.icon_header) DestroyIcon(d.icon_header);
    free(d.ver);
    free(winit);
    free(d.def_install);
    free(d.def_data);
    free(d.explicit_data);
    free(d.exact_nl);
    free(d.trees_nl);
    free(d.chosen_dir);
    if (com_hr == S_OK || com_hr == S_FALSE) CoUninitialize();
    return out_len;
}

uint32_t marrow_setup_wizard_start(const uint8_t *ver, size_t ver_len,
                                   const uint8_t *dir, size_t dir_len,
                                   uint32_t is_update, uint32_t desktop_default,
                                   uint32_t *out_desktop) {
    (void)ver; (void)ver_len;
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir) return 0;
    Wizard *w = (Wizard *)calloc(1, sizeof(Wizard));
    if (!w) {
        free(wdir);
        return 0;
    }
    InitializeCriticalSection(&w->lock);
    w->start_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    w->hinst = GetModuleHandleW(NULL);
    w->dir = wdir;
    w->is_update = is_update ? 1 : 0;
    w->desktop = desktop_default ? 1 : 0;

    DWORD pids[4];
    w->stage = find_running_pids_w(w->dir, pids, 4) > 0 ? STAGE_RUNNING : STAGE_INSTALLING;
    if (!w->start_event) {
        free_wizard(w);
        return 0;
    }

    w->btn_running[0].nButtonID = BTN_CLOSE_AND_INSTALL;
    w->btn_running[0].pszButtonText = L"Close and install";
    base_cfg(&w->cfg_running, w, 0);
    w->cfg_running.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    w->cfg_running.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    w->cfg_running.pszMainInstruction = L"Marrow Launcher is running";
    w->cfg_running.pszContent = L"Setup will close Marrow Launcher to install this version.";
    w->cfg_running.cButtons = 1;
    w->cfg_running.pButtons = w->btn_running;
    w->cfg_running.nDefaultButton = BTN_CLOSE_AND_INSTALL;

    base_cfg(&w->cfg_installing, w, 0);
    w->cfg_installing.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER;
    w->cfg_installing.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    w->cfg_installing.pszMainInstruction = L"Installing Marrow Launcher...";
    w->cfg_installing.pszContent = L"This takes a few seconds.";

    w->btn_done[0].nButtonID = BTN_LAUNCH;
    w->btn_done[0].pszButtonText = L"Launch Marrow";
    base_cfg(&w->cfg_done, w, 0);
    w->cfg_done.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    w->cfg_done.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    w->cfg_done.pszMainInstruction = L"Marrow Launcher is installed.";
    w->cfg_done.pszContent = L"You can open it now or find it in the Start menu.";
    w->cfg_done.cButtons = 1;
    w->cfg_done.pButtons = w->btn_done;
    w->cfg_done.nDefaultButton = BTN_LAUNCH;

    base_cfg(&w->cfg_failed, w, 1);
    w->cfg_failed.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    w->cfg_failed.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    w->cfg_failed.pszMainInstruction = L"Couldn't install Marrow Launcher";
    w->cfg_failed.pszContent = L"Installation failed.";

    w->thread = CreateThread(NULL, 0, wizard_thread, w, 0, NULL);
    if (!w->thread) {
        free_wizard(w);
        return 0;
    }

    WaitForSingleObject(w->start_event, INFINITE);
    if (w->cancelled) {
        WaitForSingleObject(w->thread, INFINITE);
        free_wizard(w);
        return 0;
    }
    if (out_desktop) *out_desktop = w->desktop ? 1u : 0u;
    g_wizard = w;
    return 1u;
}

uint32_t marrow_setup_wizard_finish(uint32_t ok, const uint8_t *err, size_t err_len) {
    Wizard *w = g_wizard;
    g_wizard = NULL;
    if (!w) return ok ? 0u : 2u;

    wchar_t *werr = (!ok && err_len > 0) ? utf8_to_wide(err, err_len) : NULL;
    EnterCriticalSection(&w->lock);
    free(w->err_text);
    w->err_text = werr;
    w->result_ok = ok ? 1 : 0;
    w->result_ready = 1;
    LeaveCriticalSection(&w->lock);

    WaitForSingleObject(w->thread, INFINITE);
    uint32_t ret = 2u;
    if (w->stage == STAGE_DONE) {
        ret = w->launch ? 1u : 0u;
    }
    free_wizard(w);
    return ret;
}

typedef struct {
    HINSTANCE hinst;
    HICON big;
    HICON icon_sm;
} SimpleIconCtx;

static HRESULT CALLBACK simple_icon_cb(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LONG_PTR data) {
    (void)wp; (void)lp;
    if (msg == TDN_CREATED && data) {
        SimpleIconCtx *ctx = (SimpleIconCtx *)data;
        apply_window_icons(hwnd, ctx->hinst, &ctx->big, &ctx->icon_sm);
    }
    return S_OK;
}

uint32_t marrow_setup_confirm_uninstall(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    init_common_controls_once();
    SimpleIconCtx ctx = { GetModuleHandleW(NULL), NULL, NULL };

    TASKDIALOG_BUTTON btn = { BTN_UNINSTALL, L"Uninstall" };
    TASKDIALOGCONFIG c;
    ZeroMemory(&c, sizeof(c));
    c.cbSize = sizeof(c);
    c.hInstance = ctx.hinst;
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    c.pszWindowTitle = L"Marrow Launcher";
    c.pszMainIcon = MAKEINTRESOURCEW(1);
    c.pszMainInstruction = L"Uninstall Marrow Launcher?";
    c.pszContent = L"Marrow Launcher will be removed from this computer. Your packs, worlds, and settings are kept.";
    c.pszFooter = wdir;
    c.cButtons = 1;
    c.pButtons = &btn;
    c.nDefaultButton = IDCANCEL;
    c.pfCallback = simple_icon_cb;
    c.lpCallbackData = (LONG_PTR)&ctx;

    int pressed = 0;
    HRESULT hr = call_task_dialog(&c, &pressed, NULL, NULL);
    if (ctx.big) DestroyIcon(ctx.big);
    if (ctx.icon_sm) DestroyIcon(ctx.icon_sm);
    free(wdir);
    return (SUCCEEDED(hr) && pressed == BTN_UNINSTALL) ? 1u : 0u;
}

void marrow_setup_show_error(const uint8_t *heading, size_t heading_len,
                             const uint8_t *msg, size_t msg_len) {
    wchar_t *wh = utf8_to_wide(heading, heading_len);
    wchar_t *wm = utf8_to_wide(msg, msg_len);
    init_common_controls_once();
    SimpleIconCtx ctx = { GetModuleHandleW(NULL), NULL, NULL };

    TASKDIALOGCONFIG c;
    ZeroMemory(&c, sizeof(c));
    c.cbSize = sizeof(c);
    c.hInstance = ctx.hinst;
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    c.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    c.pszWindowTitle = L"Marrow Launcher";
    c.pszMainIcon = TD_ERROR_ICON;
    c.pszMainInstruction = wh ? wh : L"Marrow Launcher";
    c.pszContent = wm ? wm : L"Something went wrong.";
    c.pfCallback = simple_icon_cb;
    c.lpCallbackData = (LONG_PTR)&ctx;

    call_task_dialog(&c, NULL, NULL, NULL);
    if (ctx.big) DestroyIcon(ctx.big);
    if (ctx.icon_sm) DestroyIcon(ctx.icon_sm);
    free(wh);
    free(wm);
}
