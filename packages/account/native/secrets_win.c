// Credential Manager. One credential holds 2560 bytes and a record can be longer, so an item is a
// small head naming one of two sets of parts, "a" or "b". A write fills the set the head does not
// name and then rewrites the head, so whatever interrupts it, the head names a whole item.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincred.h>
#include <stdint.h>
#include <string.h>

enum { NOT_THERE = -1, REFUSED = -2, MISSING = -3, TOO_LARGE = -4, FAILED = -5 };
enum { PART = 2400, PARTS_MAX = 8, NAME_MAX_LEN = 64, HEAD_LEN = 3, TARGET_LEN = 96 };

static int64_t status_of(DWORD e) {
    switch (e) {
    case ERROR_NOT_FOUND: return NOT_THERE;
    case ERROR_ACCESS_DENIED: return REFUSED;
    case ERROR_NO_SUCH_LOGON_SESSION: return MISSING;
    default: return FAILED;
    }
}

// "Marrow Launcher/<name>", and "/a0" after it for a part. Names are plain ASCII.
static int target_of(wchar_t *out, const uint8_t *name, size_t len, char set, int part) {
    static const wchar_t start[] = L"Marrow Launcher/";
    size_t at = sizeof start / sizeof *start - 1;
    if (!name || len == 0 || len > NAME_MAX_LEN) return 0;
    memcpy(out, start, sizeof start);
    for (size_t i = 0; i < len; i++) {
        if (name[i] <= ' ' || name[i] >= 127 || name[i] == '/') return 0;
        out[at++] = name[i];
    }
    if (set) {
        out[at++] = L'/';
        out[at++] = (wchar_t)set;
        out[at++] = (wchar_t)(L'0' + part);
    }
    out[at] = 0;
    return 1;
}

static int64_t put(const wchar_t *target, const uint8_t *data, DWORD len) {
    CREDENTIALW c = {0};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = (LPWSTR)target;
    c.UserName = (LPWSTR)L"Marrow";
    c.CredentialBlob = (LPBYTE)data;
    c.CredentialBlobSize = len;
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&c, 0) ? 0 : status_of(GetLastError());
}

static int64_t get(const wchar_t *target, uint8_t *out, size_t cap) {
    PCREDENTIALW c = NULL;
    if (!CredReadW(target, CRED_TYPE_GENERIC, 0, &c)) return status_of(GetLastError());
    int64_t len = c->CredentialBlobSize;
    if ((size_t)len > cap) len = TOO_LARGE;
    else if (len) memcpy(out, c->CredentialBlob, (size_t)len);
    if (c->CredentialBlob && c->CredentialBlobSize) SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
    CredFree(c);
    return len;
}

// Every part of one set, whether or not it is there.
static int64_t drop_set(const uint8_t *name, size_t len, char set) {
    wchar_t t[TARGET_LEN];
    int64_t worst = 0;
    for (int i = 0; i < PARTS_MAX; i++) {
        if (!target_of(t, name, len, set, i)) return FAILED;
        if (!CredDeleteW(t, CRED_TYPE_GENERIC, 0)) {
            int64_t s = status_of(GetLastError());
            if (s != NOT_THERE) worst = s;
        }
    }
    return worst;
}

// The head is a version, a set and how many parts it has.
static int64_t head_of(const uint8_t *name, size_t len, uint8_t head[HEAD_LEN]) {
    wchar_t t[TARGET_LEN];
    if (!target_of(t, name, len, 0, 0)) return FAILED;
    int64_t n = get(t, head, HEAD_LEN);
    if (n < 0) return n;
    if (n != HEAD_LEN || head[0] != '1' || (head[1] != 'a' && head[1] != 'b')) return FAILED;
    return head[2] >= '0' && head[2] <= '0' + PARTS_MAX ? 0 : FAILED;
}

int64_t marrow_secret_read(const uint8_t *name, size_t name_len, uint8_t *out, size_t cap) {
    uint8_t head[HEAD_LEN];
    wchar_t t[TARGET_LEN];
    int64_t s = head_of(name, name_len, head);
    if (s < 0) return s;
    size_t used = 0;
    for (int i = 0; i < head[2] - '0'; i++) {
        if (!target_of(t, name, name_len, (char)head[1], i)) return FAILED;
        int64_t n = get(t, out + used, cap - used);
        if (n < 0) return n == NOT_THERE ? FAILED : n;
        used += (size_t)n;
    }
    return (int64_t)used;
}

int64_t marrow_secret_write(const uint8_t *name, size_t name_len, const uint8_t *data, size_t len) {
    uint8_t head[HEAD_LEN];
    wchar_t t[TARGET_LEN];
    if (len > PART * PARTS_MAX) return TOO_LARGE;
    // A head that cannot be understood is replaced, and one that cannot be read is not.
    int64_t s = head_of(name, name_len, head);
    if (s == REFUSED || s == MISSING) return s;
    char was = s == 0 ? (char)head[1] : 0;
    char set = was == 'a' ? 'b' : 'a';
    int parts = (int)((len + PART - 1) / PART);
    for (int i = 0; i < parts; i++) {
        size_t from = (size_t)i * PART;
        DWORD size = (DWORD)(len - from < PART ? len - from : PART);
        s = target_of(t, name, name_len, set, i) ? put(t, data + from, size) : FAILED;
        if (s < 0) {
            drop_set(name, name_len, set);
            return s == NOT_THERE ? FAILED : s;
        }
    }
    head[0] = '1';
    head[1] = (uint8_t)set;
    head[2] = (uint8_t)('0' + parts);
    s = target_of(t, name, name_len, 0, 0) ? put(t, head, HEAD_LEN) : FAILED;
    if (s < 0) {
        drop_set(name, name_len, set);
        return s == NOT_THERE ? FAILED : s;
    }
    if (was) drop_set(name, name_len, was);
    return 0;
}

int64_t marrow_secret_delete(const uint8_t *name, size_t name_len) {
    wchar_t t[TARGET_LEN];
    if (!target_of(t, name, name_len, 0, 0)) return FAILED;
    int64_t a = drop_set(name, name_len, 'a');
    int64_t b = drop_set(name, name_len, 'b');
    if (a < 0) return a;
    if (b < 0) return b;
    return CredDeleteW(t, CRED_TYPE_GENERIC, 0) ? 0 : status_of(GetLastError());
}
