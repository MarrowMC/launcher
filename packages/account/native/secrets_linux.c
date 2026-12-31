// The Secret Service, which GNOME Keyring and KWallet both answer. libsecret is opened when it is
// first needed, so the launcher still starts on a system without it and can say what is missing.

#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

enum { NOT_THERE = -1, REFUSED = -2, MISSING = -3, TOO_LARGE = -4, FAILED = -5 };
enum { NAME_MAX_LEN = 64, VALUE_MAX = 16384 };

// libsecret's SecretSchema and GLib's GError, as their headers have them.
typedef struct { const char *name; int type; } Attribute;
typedef struct { const char *name; int flags; Attribute attributes[32]; int reserved; void *spare[7]; } Schema;
typedef struct { uint32_t domain; int code; char *message; } Error;

static const Schema SCHEMA = {"com.marrowmc.launcher", 0, {{"account", 0}, {NULL, 0}}, 0, {0}};

static char *(*lookup)(const Schema *, void *, Error **, ...);
static int (*store)(const Schema *, const char *, const char *, const char *, void *, Error **, ...);
static int (*clear_item)(const Schema *, void *, Error **, ...);
static void (*free_password)(char *);
static void (*free_error)(Error *);
// Stable enum codes from libsecret (SecretError) and GLib/GIO (GIOErrorEnum, GDBusError).
enum {
    SECRET_ERR_IS_LOCKED = 2,

    IO_ERR_NOT_FOUND = 1,
    IO_ERR_PERMISSION_DENIED = 14,
    IO_ERR_CANCELLED = 19,

    DBUS_ERR_SERVICE_UNKNOWN = 2,
    DBUS_ERR_NAME_HAS_NO_OWNER = 3,
    DBUS_ERR_ACCESS_DENIED = 9,
    DBUS_ERR_AUTH_FAILED = 10,
    DBUS_ERR_NO_SERVER = 11,
    DBUS_ERR_SPAWN_EXEC_FAILED = 23,
    DBUS_ERR_SPAWN_CHILD_EXITED = 25,
    DBUS_ERR_SPAWN_CHILD_SIGNALED = 26,
    DBUS_ERR_SPAWN_FAILED = 27,
    DBUS_ERR_SPAWN_SETUP_FAILED = 28,
    DBUS_ERR_SPAWN_CONFIG_INVALID = 29,
    DBUS_ERR_SPAWN_SERVICE_INVALID = 30,
    DBUS_ERR_SPAWN_SERVICE_NOT_FOUND = 31,
    DBUS_ERR_SPAWN_PERMISSIONS_INVALID = 32,
    DBUS_ERR_SPAWN_FILE_INVALID = 33,
};

static uint32_t (*secret_domain)(void);
static uint32_t (*io_domain)(void);
static uint32_t (*dbus_domain)(void);
static int ready;

static void load(void) {
    void *lib = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);
    void *glib = dlopen("libglib-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib || !glib) return;
    *(void **)&lookup = dlsym(lib, "secret_password_lookup_sync");
    *(void **)&store = dlsym(lib, "secret_password_store_sync");
    *(void **)&clear_item = dlsym(lib, "secret_password_clear_sync");
    *(void **)&free_password = dlsym(lib, "secret_password_free");
    *(void **)&secret_domain = dlsym(lib, "secret_error_get_quark");
    *(void **)&free_error = dlsym(glib, "g_error_free");
    void *gio = dlopen("libgio-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (gio) {
        *(void **)&io_domain = dlsym(gio, "g_io_error_quark");
        *(void **)&dbus_domain = dlsym(gio, "g_dbus_error_quark");
    }
    ready = lookup && store && clear_item && free_password && secret_domain && free_error;
}

static int is_ready(void) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, load);
    return ready;
}

static int64_t classify_error(uint32_t domain, int code, uint32_t secret_q, uint32_t io_q, uint32_t dbus_q) {
    if (secret_q && domain == secret_q) {
        return code == SECRET_ERR_IS_LOCKED ? REFUSED : FAILED;
    }
    if (io_q && domain == io_q) {
        switch (code) {
        case IO_ERR_CANCELLED:
        case IO_ERR_PERMISSION_DENIED: return REFUSED;
        case IO_ERR_NOT_FOUND: return MISSING;
        default: return FAILED;
        }
    }
    if (dbus_q && domain == dbus_q) {
        switch (code) {
        case DBUS_ERR_SERVICE_UNKNOWN:
        case DBUS_ERR_NAME_HAS_NO_OWNER:
        case DBUS_ERR_NO_SERVER:
        case DBUS_ERR_SPAWN_EXEC_FAILED:
        case DBUS_ERR_SPAWN_CHILD_EXITED:
        case DBUS_ERR_SPAWN_CHILD_SIGNALED:
        case DBUS_ERR_SPAWN_FAILED:
        case DBUS_ERR_SPAWN_SETUP_FAILED:
        case DBUS_ERR_SPAWN_CONFIG_INVALID:
        case DBUS_ERR_SPAWN_SERVICE_INVALID:
        case DBUS_ERR_SPAWN_SERVICE_NOT_FOUND:
        case DBUS_ERR_SPAWN_PERMISSIONS_INVALID:
        case DBUS_ERR_SPAWN_FILE_INVALID: return MISSING;
        case DBUS_ERR_ACCESS_DENIED:
        case DBUS_ERR_AUTH_FAILED: return REFUSED;
        default: return FAILED;
        }
    }
    return FAILED;
}

static int64_t status_of(Error *e) {
    uint32_t sq = secret_domain ? secret_domain() : 0u;
    uint32_t iq = io_domain ? io_domain() : 0u;
    uint32_t dq = dbus_domain ? dbus_domain() : 0u;
    int64_t s = classify_error(e->domain, e->code, sq, iq, dq);
    free_error(e);
    return s;
}

static int text_of(char *out, size_t cap, const uint8_t *from, size_t len) {
    if (!from || len == 0 || len >= cap || memchr(from, 0, len)) return 0;
    if (len) memcpy(out, from, len);
    out[len] = 0;
    return 1;
}

int64_t marrow_secret_read(const uint8_t *name, size_t name_len, uint8_t *out, size_t cap) {
    char account[NAME_MAX_LEN + 1];
    Error *e = NULL;
    if (!is_ready()) return MISSING;
    if (!text_of(account, sizeof account, name, name_len)) return FAILED;
    char *found = lookup(&SCHEMA, NULL, &e, "account", account, NULL);
    if (e) return status_of(e);
    if (!found) return NOT_THERE;
    size_t len = strlen(found);
    if (len && len <= cap) memcpy(out, found, len);
    // libsecret wipes it as it frees it.
    free_password(found);
    return len <= cap ? (int64_t)len : TOO_LARGE;
}

int64_t marrow_secret_write(const uint8_t *name, size_t name_len, const uint8_t *data, size_t len) {
    char account[NAME_MAX_LEN + 1];
    char value[VALUE_MAX + 1];
    Error *e = NULL;
    if (!is_ready()) return MISSING;
    if (len > VALUE_MAX) return TOO_LARGE;
    if (!text_of(account, sizeof account, name, name_len) || !text_of(value, sizeof value, data, len)) return FAILED;
    int ok = store(&SCHEMA, NULL, "Marrow Launcher", value, NULL, &e, "account", account, NULL);
    explicit_bzero(value, sizeof value);
    if (e) return status_of(e);
    return ok ? 0 : FAILED;
}

int64_t marrow_secret_delete(const uint8_t *name, size_t name_len) {
    char account[NAME_MAX_LEN + 1];
    Error *e = NULL;
    if (!is_ready()) return MISSING;
    if (!text_of(account, sizeof account, name, name_len)) return FAILED;
    int gone = clear_item(&SCHEMA, NULL, &e, "account", account, NULL);
    if (e) return status_of(e);
    return gone ? 0 : NOT_THERE;
}
