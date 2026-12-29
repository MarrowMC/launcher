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

// Resolves `path` to a canonical local drive path, expanding 8.3 short names and resolving
// symlinks/junctions on the deepest existing ancestor prefix via GetFinalPathNameByHandleW.
// Returns 0 (fail closed) on UNC/device paths, dangling reparse points, or access errors.
uint64_t marrow_setup_full_path(const uint8_t *path, size_t len, uint8_t *out, size_t cap) {
    wchar_t *w = utf8_to_wide(path, len);
    if (!w || !w[0]) {
        free(w);
        return 0;
    }
    DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
    if (need == 0) {
        free(w);
        return 0;
    }
    wchar_t *full = (wchar_t *)malloc(((size_t)need + 1) * sizeof(wchar_t));
    if (!full) {
        free(w);
        return 0;
    }
    DWORD got = GetFullPathNameW(w, need + 1, full, NULL);
    free(w);
    if (got == 0 || got > need) {
        free(full);
        return 0;
    }
    norm_slashes(full);
    if (!is_drive_path_w(full)) {
        free(full);
        return 0;
    }

    size_t flen = wcslen(full);
    wchar_t *prefix = wdup(full);
    if (!prefix) {
        free(full);
        return 0;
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
    if (!resolved) return 0;
    norm_slashes(resolved);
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

uint32_t marrow_setup_remove_tree(const uint8_t *dir, size_t dir_len) {
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wdir || !wdir[0]) {
        free(wdir);
        return 0;
    }
    int ok = remove_tree_w(wdir);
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
    call_task_dialog(&w->cfg_welcome, &button, NULL, &verified);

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

uint32_t marrow_setup_wizard_start(const uint8_t *ver, size_t ver_len,
                                   const uint8_t *dir, size_t dir_len,
                                   uint32_t is_update, uint32_t desktop_default,
                                   uint32_t *out_desktop) {
    wchar_t *wver = utf8_to_wide(ver, ver_len);
    wchar_t *wdir = utf8_to_wide(dir, dir_len);
    if (!wver || !wdir) {
        free(wver); free(wdir);
        return 0;
    }
    Wizard *w = (Wizard *)calloc(1, sizeof(Wizard));
    if (!w) {
        free(wver); free(wdir);
        return 0;
    }
    InitializeCriticalSection(&w->lock);
    w->start_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    w->hinst = GetModuleHandleW(NULL);
    w->dir = wdir;
    w->is_update = is_update ? 1 : 0;
    w->desktop = desktop_default ? 1 : 0;
    w->stage = STAGE_WELCOME;

    size_t ccap = wcslen(wver) + 128;
    size_t fcap = wcslen(wdir) + 32;
    w->welcome_content = (wchar_t *)malloc(ccap * sizeof(wchar_t));
    w->welcome_footer = (wchar_t *)malloc(fcap * sizeof(wchar_t));
    if (!w->start_event || !w->welcome_content || !w->welcome_footer) {
        free(wver);
        free_wizard(w);
        return 0;
    }
    _snwprintf_s(w->welcome_content, ccap, _TRUNCATE,
                 L"Version %ls, for your Windows account only. No administrator rights needed.", wver);
    _snwprintf_s(w->welcome_footer, fcap, _TRUNCATE, L"Installs in %ls", wdir);
    free(wver);

    w->btn_welcome[0].nButtonID = BTN_INSTALL;
    w->btn_welcome[0].pszButtonText = L"Install";
    base_cfg(&w->cfg_welcome, w, 0);
    w->cfg_welcome.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION |
                             (w->desktop ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    w->cfg_welcome.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    w->cfg_welcome.pszMainInstruction = w->is_update ? L"Update Marrow Launcher" : L"Install Marrow Launcher";
    w->cfg_welcome.pszContent = w->welcome_content;
    w->cfg_welcome.pszFooter = w->welcome_footer;
    w->cfg_welcome.pszVerificationText = L"Create a desktop shortcut";
    w->cfg_welcome.cButtons = 1;
    w->cfg_welcome.pButtons = w->btn_welcome;
    w->cfg_welcome.nDefaultButton = BTN_INSTALL;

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
