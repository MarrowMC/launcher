// net_wire.h over the system's libcurl. One thread drives every request, so that they share
// connections; callers hand it work and wait in net_core.h.
#define _GNU_SOURCE
#include <curl/curl.h>
#include <pthread.h>
#include <stdbool.h>

struct Exchange;

typedef struct {
    CURL *easy;
    struct curl_slist *headers;
    char *head;
    size_t head_len;
    bool paused;
    // Work for the driving thread, guarded by the core's lock like `paused`. Once `handed` over,
    // only that thread touches the handle.
    bool handed;
    struct Exchange *next;
    bool queued;
    bool start;
    bool resume;
    bool stop;
    // Only the driving thread uses these.
    bool running;
    bool over;
} Sys;

#include "net_core.h"

// A reader that falls this far behind makes the server wait.
enum { BufferMax = 512 * 1024, HeadMax = 256 * 1024 };

static pthread_once_t driver_once = PTHREAD_ONCE_INIT;
static CURLM *multi;
static Exchange *queue;

static uint32_t fault_of(CURLcode code) {
    switch (code) {
    case CURLE_OK:
        return NetOk;
    case CURLE_OPERATION_TIMEDOUT:
        return NetTimeout;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_COULDNT_CONNECT:
        return NetOffline;
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
    case CURLE_SSL_INVALIDCERTSTATUS:
        return NetUntrusted;
    case CURLE_URL_MALFORMAT:
    case CURLE_UNSUPPORTED_PROTOCOL:
        return NetInvalid;
    default:
        return NetBroken;
    }
}

static size_t on_header(char *line, size_t one, size_t len, void *context) {
    (void)one;
    Exchange *x = context;
    // A new status line follows an interim answer, whose lines are dropped.
    if (len >= 5 && !memcmp(line, "HTTP/", 5)) x->sys.head_len = 0;
    if (x->sys.head_len + len > HeadMax) return 0;
    if (len == 2 && line[0] == '\r') {
        long status = 0;
        curl_easy_getinfo(x->sys.easy, CURLINFO_RESPONSE_CODE, &status);
        // Lines after the body are trailers, which nobody asked for.
        if (status < 200 || x->headed) return len;
        char *head = x->sys.head;
        size_t head_len = x->sys.head_len;
        x->sys.head = NULL;
        x->sys.head_len = 0;
        core_head(x, (uint32_t)status, head, head_len);
        return len;
    }
    if (len) {
        char *grown = realloc(x->sys.head, x->sys.head_len + len);
        if (!grown) return 0;
        x->sys.head = grown;
        memcpy(grown + x->sys.head_len, line, len);
        x->sys.head_len += len;
    }
    return len;
}

static size_t on_body(char *bytes, size_t one, size_t len, void *context) {
    (void)one;
    Exchange *x = context;
    size_t answer = len;
    lock();
    if (x->left && x->left + len > BufferMax) {
        x->sys.paused = true;
        answer = CURL_WRITEFUNC_PAUSE;
    } else {
        if (x->start && x->left) memmove(x->buf, x->buf + x->start, x->left);
        x->start = 0;
        if (x->left + len > x->cap) {
            size_t cap = x->left + len > 64 * 1024 ? BufferMax + CURL_MAX_WRITE_SIZE : 64 * 1024;
            if (cap < x->left + len) cap = x->left + len;
            uint8_t *grown = realloc(x->buf, cap);
            if (grown) {
                x->buf = grown;
                x->cap = cap;
            } else {
                answer = 0;
            }
        }
        if (answer && len) {
            memcpy(x->buf + x->left, bytes, len);
            x->left += len;
        }
    }
    core_signal();
    unlock();
    return answer;
}

// Gives up the system's reference. The exchange may be gone afterwards.
static void retire(Exchange *x, uint32_t fault) {
    if (x->sys.over) return;
    x->sys.over = true;
    if (x->sys.running) curl_multi_remove_handle(multi, x->sys.easy);
    core_end(x, fault);
    core_let_go(x);
}

static void run_queue(void) {
    for (;;) {
        lock();
        Exchange *x = queue;
        if (!x) {
            unlock();
            return;
        }
        queue = x->sys.next;
        x->sys.queued = false;
        bool start = x->sys.start, resume = x->sys.resume, stop = x->sys.stop;
        x->sys.start = x->sys.resume = false;
        unlock();
        if (stop) {
            retire(x, NetCancelled);
        } else if (start) {
            x->sys.running = curl_multi_add_handle(multi, x->sys.easy) == CURLM_OK;
            if (!x->sys.running) retire(x, NetBroken);
        } else if (resume && !x->sys.over) {
            curl_easy_pause(x->sys.easy, CURLPAUSE_CONT);
        }
        // The queue's own reference.
        core_let_go(x);
    }
}

static void *drive(void *unused) {
    (void)unused;
    for (;;) {
        run_queue();
        int running = 0;
        curl_multi_perform(multi, &running);
        CURLMsg *m;
        int more;
        while ((m = curl_multi_info_read(multi, &more))) {
            if (m->msg != CURLMSG_DONE) continue;
            CURLcode code = m->data.result;
            Exchange *x = NULL;
            curl_easy_getinfo(m->easy_handle, CURLINFO_PRIVATE, (char **)&x);
            retire(x, fault_of(code));
        }
        curl_multi_poll(multi, NULL, 0, 60000, NULL);
    }
    return NULL;
}

static void start_driver(void) {
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return;
    CURLM *m = curl_multi_init();
    if (!m) return;
    curl_multi_setopt(m, CURLMOPT_MAXCONNECTS, 64L);
    multi = m;
    pthread_t thread;
    if (pthread_create(&thread, NULL, drive, NULL) != 0) {
        multi = NULL;
        curl_multi_cleanup(m);
        return;
    }
    pthread_detach(thread);
}

// Under the lock.
static void enqueue(Exchange *x) {
    if (x->sys.queued) return;
    x->sys.queued = true;
    x->sys.next = NULL;
    x->refs++;
    Exchange **end = &queue;
    while (*end) end = &(*end)->sys.next;
    *end = x;
}

static char *text_of(const uint8_t *bytes, size_t len) {
    if (len > 1024 * 1024 || (len && (!bytes || memchr(bytes, '\0', len)))) return NULL;
    char *text = calloc(1, len + 1);
    if (text && len) memcpy(text, bytes, len);
    return text;
}

static bool has_userinfo(const char *url) {
    const char *at = strstr(url, "://");
    if (!at) return false;
    for (at += 3; *at && *at != '/' && *at != '?' && *at != '#'; at++) {
        if (*at == '@' || *at == '\\') return true;
    }
    return false;
}

static bool is_loopback(const char *url) {
    if (strncmp(url, "http://127.0.0.1", 16) != 0) return false;
    const char *at = url + 16;
    if (*at == ':') {
        at++;
        if (*at < '1' || *at > '9') return false;
        uint32_t port = 0;
        while (*at >= '0' && *at <= '9') {
            port = port * 10 + (uint32_t)(*at - '0');
            if (port > 65535) return false;
            at++;
        }
    }
    return *at == '/' || *at == '\0';
}

static bool add_header(Exchange *x, const char *line) {
    struct curl_slist *longer = curl_slist_append(x->sys.headers, line);
    if (longer) x->sys.headers = longer;
    return longer != NULL;
}

static bool set_up(Exchange *x, const char *url, const char *method, char *headers, uint32_t options) {
    CURL *e = x->sys.easy;
    if (has_userinfo(url)) return false;
    bool loopback = (options & NetLoopback) && is_loopback(url);
    if (!loopback && strncmp(url, "https://", 8) != 0) return false;
    // curl's own ideas about a body, which the caller has not asked for.
    bool ok = add_header(x, "Expect:") && (strcasestr(headers, "content-type:") || add_header(x, "Content-Type:"));
    char *rest = headers;
    for (char *line; ok && (line = strsep(&rest, "\r\n"));) {
        if (*line) ok = add_header(x, line);
    }
    if (!ok) return false;
#if LIBCURL_VERSION_NUM >= 0x075500
    ok = curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, loopback ? "http" : "https") == CURLE_OK;
#else
    ok = curl_easy_setopt(e, CURLOPT_PROTOCOLS, (long)(loopback ? CURLPROTO_HTTP : CURLPROTO_HTTPS)) == CURLE_OK;
#endif
    ok = ok && curl_easy_setopt(e, CURLOPT_URL, url) == CURLE_OK;
    ok = ok && curl_easy_setopt(e, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2) == CURLE_OK;
    ok = ok && curl_easy_setopt(e, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK;
    ok = ok && curl_easy_setopt(e, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK;
    ok = ok && curl_easy_setopt(e, CURLOPT_HTTPHEADER, x->sys.headers) == CURLE_OK;
    if (!ok) return false;
    if (x->request_len) {
        curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)x->request_len);
        curl_easy_setopt(e, CURLOPT_POSTFIELDS, x->request);
    } else if (!strcmp(method, "POST")) {
        curl_easy_setopt(e, CURLOPT_POSTFIELDS, "");
    }
    if (!strcmp(method, "HEAD")) curl_easy_setopt(e, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(e, CURLOPT_CUSTOMREQUEST, method);
    char ua[128];
    lock();
    memcpy(ua, net_agent, sizeof ua);
    unlock();
    if (curl_easy_setopt(e, CURLOPT_USERAGENT, ua) != CURLE_OK) return false;
    curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(e, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    // Match Windows' 5 s resolve/connect cap so an unreachable host fails promptly.
    long reach = (long)(x->timeout_ms > 0 && x->timeout_ms < 5000 ? x->timeout_ms : 5000);
    curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, reach);
    if (options & NetVerbatim) {
        curl_easy_setopt(e, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
        curl_easy_setopt(e, CURLOPT_HTTP_CONTENT_DECODING, 0L);
    } else {
        curl_easy_setopt(e, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_2TLS);
        curl_easy_setopt(e, CURLOPT_ACCEPT_ENCODING, "gzip, deflate");
    }
    curl_easy_setopt(e, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(e, CURLOPT_HEADERDATA, x);
    curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(e, CURLOPT_WRITEDATA, x);
    curl_easy_setopt(e, CURLOPT_PRIVATE, x);
    return true;
}

static uint32_t sys_start(Exchange *x, const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, uint32_t options) {
    pthread_once(&driver_once, start_driver);
    if (!multi || !(x->sys.easy = curl_easy_init())) return NetBroken;
    char *url_text = text_of(url, url_len);
    char *method_text = text_of(method, method_len);
    char *headers_text = text_of(headers, headers_len);
    bool ok = url_text && method_text && headers_text && set_up(x, url_text, method_text, headers_text, options);
    free(url_text);
    free(method_text);
    wipe_free(headers_text, headers_len);
    if (!ok) return NetInvalid;
    lock();
    x->refs++;
    x->sys.start = true;
    x->sys.handed = true;
    enqueue(x);
    unlock();
    curl_multi_wakeup(multi);
    return NetOk;
}

static void sys_more(Exchange *x) {
    lock();
    bool resume = x->sys.paused;
    x->sys.paused = false;
    if (resume) {
        x->sys.resume = true;
        enqueue(x);
    }
    unlock();
    if (resume) curl_multi_wakeup(multi);
}

static void sys_stop(Exchange *x) {
    lock();
    bool handed = x->sys.handed;
    if (handed) {
        x->sys.stop = true;
        enqueue(x);
    }
    unlock();
    if (handed) curl_multi_wakeup(multi);
}

static void sys_free(Exchange *x) {
    if (x->sys.easy) curl_easy_cleanup(x->sys.easy);
    for (struct curl_slist *h = x->sys.headers; h; h = h->next) wipe(h->data, strlen(h->data));
    curl_slist_free_all(x->sys.headers);
    free(x->sys.head);
}