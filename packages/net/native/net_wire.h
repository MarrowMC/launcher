// The C side of `extern service Native` in system.blood. net_core.h is the part every system
// shares; each net_*.c puts one operating system's own HTTP client under it.
//
// An exchange is one request and its answer, named by a number that is never 0 and never reused.
// Any thread may make any call. Only `marrow_net_wait` blocks. Nothing here logs.
#ifndef MARROW_NET_WIRE_H
#define MARROW_NET_WIRE_H

#include <stddef.h>
#include <stdint.h>

#define NET_AGENT "MarrowLauncher/0.1"

// The same numbers as `fault_of` in system.blood.
enum {
    NetOk = 0,
    NetInvalid = 1,
    NetOffline = 2,
    NetTimeout = 3,
    NetUntrusted = 4,
    NetBroken = 5,
    NetCancelled = 6
};

enum {
    // Lets a test talk to http://127.0.0.1 and nothing else that is not https.
    NetLoopback = 1,
    // A file: its body is handed over as it was sent, and it has a connection to itself.
    NetVerbatim = 2
};

// Exchanges alive at once. An exchange waits in slot `id % NetSlots`, which no other live one has.
enum { NetSlots = 512 };

// Sets the User-Agent header once, before the first request starts. Returns 1 when taken, or 0 if
// already set, after a request has started, empty, 128 bytes or longer, or outside printable ASCII.
uint32_t marrow_net_set_agent(const uint8_t *agent, size_t len);

// Sends a request and returns at once: its number, or 0 with `fault` saying why not. `headers` is
// "Name: value\r\n" lines. The head may take `timeout_ms`, and so may each later wait for the body.
// Redirects are answers like any other.
uint64_t marrow_net_start(const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len,
                          uint64_t timeout_ms, uint32_t options, uint32_t *fault);

// 1 when the head (or, with `body`, something of the body or its end) is there or never will be,
// which `fault` tells. Otherwise 0: the exchange now counts as waited for, `left_ms` at most.
uint32_t marrow_net_arm(uint64_t id, uint32_t body, uint64_t *left_ms, uint32_t *fault);

// Blocks until exchanges that are waited for have something, at most `left_ms`, and writes their
// slots. One thread at a time does this for everyone.
uint64_t marrow_net_wait(uint64_t left_ms, uint32_t *slots, size_t cap);

// The slot of an exchange that is still waited for, or `NetSlots`.
uint64_t marrow_net_heir(void);

// Copies the head, a status line and then header lines each ended by "\r\n", and returns its whole
// length, which may be more than `cap`.
uint64_t marrow_net_head(uint64_t id, uint8_t *out, size_t cap, uint32_t *status);

// Copies what has arrived of the body. 0 after `marrow_net_arm` said 1 is its end.
uint64_t marrow_net_read(uint64_t id, uint8_t *out, size_t cap);

// Ends the exchange and forgets it. Whoever waits for it is told `NetCancelled`.
void marrow_net_close(uint64_t id);

// Tells everyone who waits `NetCancelled`. Requests started later are not affected.
void marrow_net_cancel_all(void);

#endif