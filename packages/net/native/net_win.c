// net_wire.h over WinHTTP, asynchronous so that a request can be given one deadline and be
// cancelled from another thread.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0A00
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <winhttp.h>
#include <stdbool.h>

typedef struct {
    HINTERNET connection;
    HINTERNET request;
    // Held shared while the handle is used and alone while it is closed, so that a number Windows
    // has given to another request by then is never used by mistake.
    SRWLOCK in_use;
    bool bodiless;
    // WinHTTP reports a connection that was cut as the end of the body, so the bytes are counted.
    bool counted;
    ULONGLONG promised;
    ULONGLONG got;
} Sys;

#include "net_core.h"

enum { ChunkSize = 64 * 1024 };

static INIT_ONCE session_once = INIT_ONCE_STATIC_INIT;
static HINTERNET session;

static uint32_t fault_of(DWORD error) {
    switch (error) {
    case ERROR_WINHTTP_TIMEOUT:
        return NetTimeout;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return NetOffline;
    case ERROR_WINHTTP_SECURE_FAILURE:
    case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
    case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
    case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
    case ERROR_WINHTTP_SECURE_INVALID_CA:
    case ERROR_WINHTTP_SECURE_CERT_REV_FAILED:
    case ERROR_WINHTTP_SECURE_INVALID_CERT:
    case ERROR_WINHTTP_SECURE_CERT_REVOKED:
    case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE:
    case ERROR_WINHTTP_SECURE_FAILURE_PROXY:
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED:
        return NetUntrusted;
    case ERROR_WINHTTP_OPERATION_CANCELLED:
        return NetCancelled;
    case ERROR_WINHTTP_INVALID_URL:
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME:
        return NetInvalid;
    default:
        return NetBroken;
    }
}

static bool take_head(Exchange *x, HINTERNET request) {
    DWORD code = 0;
    DWORD size = sizeof code;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &code, &size, WINHTTP_NO_HEADER_INDEX)) {
        return false;
    }
    size = sizeof x->sys.promised;
    x->sys.counted = !x->sys.bodiless && code != HTTP_STATUS_NO_CONTENT && code != HTTP_STATUS_NOT_MODIFIED &&
                     WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                                         WINHTTP_HEADER_NAME_BY_INDEX, &x->sys.promised, &size, WINHTTP_NO_HEADER_INDEX);
    size = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, NULL, &size,
                        WINHTTP_NO_HEADER_INDEX);
    WCHAR *wide = calloc(1, size + sizeof(WCHAR));
    if (!wide) return false;
    DWORD room = size;
    char *head = NULL;
    int n = 0;
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, wide, &room,
                            WINHTTP_NO_HEADER_INDEX)) {
        n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
        head = n > 0 ? calloc(1, (size_t)n) : NULL;
        if (head) WideCharToMultiByte(CP_UTF8, 0, wide, -1, head, n, NULL, NULL);
    }
    wipe_free(wide, size);
    if (!head) return false;
    core_head(x, code, head, (size_t)n - 1);
    return true;
}

static void CALLBACK on_change(HINTERNET request, DWORD_PTR context, DWORD what, LPVOID info, DWORD info_len) {
    Exchange *x = (Exchange *)context;
    if (!x) return;
    BOOL ok = TRUE;
    switch (what) {
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        ok = WinHttpReceiveResponse(request, NULL);
        break;
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        if (!take_head(x, request)) {
            core_end(x, NetBroken);
            break;
        }
        ok = WinHttpReadData(request, x->buf, ChunkSize, NULL);
        break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        if (info_len == 0) {
            core_end(x, x->sys.counted && x->sys.got != x->sys.promised ? NetBroken : NetOk);
            break;
        }
        x->sys.got += info_len;
        lock();
        x->start = 0;
        x->left = info_len;
        core_signal();
        unlock();
        break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        core_end(x, fault_of(((WINHTTP_ASYNC_RESULT *)info)->dwError));
        break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        core_end(x, NetCancelled);
        core_let_go(x);
        break;
    default:
        break;
    }
    if (!ok) core_end(x, fault_of(GetLastError()));
}

static BOOL CALLBACK start_session(PINIT_ONCE once, PVOID param, PVOID *out) {
    (void)once;
    (void)param;
    (void)out;
    WCHAR ua[128] = {0};
    lock();
    for (size_t i = 0; i < sizeof net_agent - 1 && net_agent[i]; i++) ua[i] = (uint8_t)net_agent[i];
    unlock();
    HINTERNET s = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (!s) return FALSE;
    // Windows 10 refuses the whole option when it names TLS 1.3.
    DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) {
        tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof tls)) {
            WinHttpCloseHandle(s);
            return FALSE;
        }
    }
    // The rest only makes it faster, so an older Windows may refuse any of it.
    DWORD http2 = WINHTTP_PROTOCOL_FLAG_HTTP2;
    WinHttpSetOption(s, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http2, sizeof http2);
    BOOL on = TRUE;
    WinHttpSetOption(s, WINHTTP_OPTION_IPV6_FAST_FALLBACK, &on, sizeof on);
    session = s;
    return TRUE;
}

static WCHAR *widen(const uint8_t *text, size_t len) {
    if (len > 1024 * 1024 || (len && (!text || memchr(text, '\0', len)))) return NULL;
    WCHAR *wide = calloc(len + 1, sizeof(WCHAR));
    // Blood has already refused anything that is not plain ASCII.
    for (size_t i = 0; wide && i < len; i++) wide[i] = text[i];
    return wide;
}

static bool has_userinfo(const WCHAR *url) {
    const WCHAR *at = wcsstr(url, L"://");
    if (!at) return false;
    for (at += 3; *at && *at != L'/' && *at != L'?' && *at != L'#'; at++) {
        if (*at == L'@' || *at == L'\\') return true;
    }
    return false;
}

static bool is_loopback_url(const WCHAR *url) {
    if (wcsncmp(url, L"http://127.0.0.1", 16) != 0) return false;
    const WCHAR *at = url + 16;
    if (*at == L':') {
        at++;
        if (*at < L'1' || *at > L'9') return false;
        uint32_t port = 0;
        while (*at >= L'0' && *at <= L'9') {
            port = port * 10 + (uint32_t)(*at - L'0');
            if (port > 65535) return false;
            at++;
        }
    }
    return *at == L'/' || *at == L'\0';
}

static uint32_t open_request(Exchange *x, const WCHAR *url, size_t url_len, const WCHAR *method, uint32_t options) {
    if (has_userinfo(url)) return NetInvalid;
    URL_COMPONENTS parts = {.dwStructSize = sizeof parts,
                            .dwHostNameLength = (DWORD)-1,
                            .dwUserNameLength = (DWORD)-1,
                            .dwPasswordLength = (DWORD)-1,
                            .dwUrlPathLength = (DWORD)-1};
    if (!WinHttpCrackUrl(url, (DWORD)url_len, 0, &parts)) return NetInvalid;
    WCHAR host[256] = {0};
    if (parts.dwUserNameLength || parts.dwPasswordLength || !parts.dwHostNameLength || parts.dwHostNameLength > 255) return NetInvalid;
    memcpy(host, parts.lpszHostName, parts.dwHostNameLength * sizeof(WCHAR));
    bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && !((options & NetLoopback) && parts.nScheme == INTERNET_SCHEME_HTTP && !wcscmp(host, L"127.0.0.1") && is_loopback_url(url))) return NetInvalid;
    x->sys.connection = WinHttpConnect(session, host, parts.nPort, 0);
    if (!x->sys.connection) return fault_of(GetLastError());
    // The query follows the path in the same text, so the path runs to its end.
    x->sys.request = WinHttpOpenRequest(x->sys.connection, method, parts.dwUrlPathLength ? parts.lpszUrlPath : L"/", NULL,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                        WINHTTP_FLAG_ESCAPE_DISABLE | (secure ? WINHTTP_FLAG_SECURE : 0));
    return x->sys.request ? NetOk : fault_of(GetLastError());
}

static bool set_up(Exchange *x, const WCHAR *method, const WCHAR *headers, size_t headers_len, uint32_t options) {
    HINTERNET request = x->sys.request;
    // Disable built-in HTTP authentication as well as redirects and cookies so WinHTTP never
    // attempts automatic Negotiate/NTLM sign-in on IP-literal or loopback hosts. Explicit caller
    // headers such as Authorization: Bearer are still sent via WinHttpAddRequestHeaders below.
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)) return false;
    // Never send the player's Windows sign-in automatically to a server or a proxy.
    DWORD logon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_AUTOLOGON_POLICY, &logon, sizeof logon)) return false;
    x->sys.bodiless = !wcscmp(method, L"HEAD");
    int wait = (int)x->timeout_ms;
    // A server that is there takes a connection at once, or after a lost packet or two. This is for
    // each of its addresses, so a dead one does not keep the next from being tried.
    int reach = wait > 0 && wait < 5000 ? wait : 5000;
    if (!WinHttpSetTimeouts(request, reach, reach, wait, wait)) return false;
    if (options & NetVerbatim) {
        // HTTP/2 would send every file down one connection: 400 of Minecraft's took 2.5 to 2.9 s
        // that way and 1.5 to 2.5 s over HTTP/1.1.
        DWORD http1 = 0;
        WinHttpSetOption(request, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &http1, sizeof http1);
    } else {
        DWORD all = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &all, sizeof all);
    }
    return !headers_len || WinHttpAddRequestHeaders(request, headers, (DWORD)headers_len, WINHTTP_ADDREQ_FLAG_ADD);
}

static uint32_t sys_start(Exchange *x, const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, uint32_t options) {
    if (!InitOnceExecuteOnce(&session_once, start_session, NULL, NULL)) return NetBroken;
    if (!(x->buf = malloc(ChunkSize))) return NetBroken;
    x->cap = ChunkSize;
    WCHAR *wide_url = widen(url, url_len);
    WCHAR *wide_method = widen(method, method_len);
    WCHAR *wide_headers = widen(headers, headers_len);
    uint32_t fault = NetInvalid;
    AcquireSRWLockShared(&x->sys.in_use);
    if (wide_url && wide_method && wide_headers) {
        fault = open_request(x, wide_url, url_len, wide_method, options);
        if (fault == NetOk && !set_up(x, wide_method, wide_headers, headers_len, options)) fault = NetInvalid;
    }
    if (fault == NetOk) {
        // From here WinHTTP holds a reference, which its last callback gives back.
        DWORD_PTR context = (DWORD_PTR)x;
        lock();
        x->refs++;
        unlock();
        if (!WinHttpSetOption(x->sys.request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context) ||
            WinHttpSetStatusCallback(x->sys.request, on_change,
                                     WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES,
                                     0) == WINHTTP_INVALID_STATUS_CALLBACK) {
            core_let_go(x);
            fault = NetBroken;
        } else if (!WinHttpSendRequest(x->sys.request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, x->request, (DWORD)x->request_len,
                                       (DWORD)x->request_len, context)) {
            fault = fault_of(GetLastError());
        }
    }
    ReleaseSRWLockShared(&x->sys.in_use);
    wipe_free(wide_url, url_len * sizeof(WCHAR));
    wipe_free(wide_method, method_len * sizeof(WCHAR));
    wipe_free(wide_headers, headers_len * sizeof(WCHAR));
    return fault;
}

static void sys_more(Exchange *x) {
    AcquireSRWLockShared(&x->sys.in_use);
    if (x->sys.request && !WinHttpReadData(x->sys.request, x->buf, ChunkSize, NULL)) {
        core_end(x, fault_of(GetLastError()));
    }
    ReleaseSRWLockShared(&x->sys.in_use);
}

static void sys_stop(Exchange *x) {
    AcquireSRWLockExclusive(&x->sys.in_use);
    HINTERNET request = x->sys.request;
    x->sys.request = NULL;
    if (request) WinHttpCloseHandle(request);
    ReleaseSRWLockExclusive(&x->sys.in_use);
}

static void sys_free(Exchange *x) {
    if (x->sys.connection) WinHttpCloseHandle(x->sys.connection);
}