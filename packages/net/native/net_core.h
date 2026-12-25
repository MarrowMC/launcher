// What every system shares: the table of exchanges, who waits for which, and their deadlines.
//
// The including file defines `Sys` first and then the four `sys_` functions. One lock guards every
// exchange. It is never held across a call into the system, which may call back at once.
#ifndef MARROW_NET_CORE_H
#define MARROW_NET_CORE_H

#include "net_wire.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct Exchange {
    uint64_t id;
    uint64_t timeout_ms;
    uint64_t deadline;
    // One for the table, one for the system until its last word, one for each call in progress.
    int refs;
    bool armed;
    bool armed_body;
    // Closed by another thread than the one that waits, which still has to be told.
    bool closed;
    bool headed;
    bool ended;
    uint32_t fault;
    uint32_t status;
    char *head;
    size_t head_len;
    uint8_t *request;
    size_t request_len;
    // Bytes that arrived and were not read yet: `left` of them from `start`.
    uint8_t *buf;
    size_t cap;
    size_t start;
    size_t left;
    Sys sys;
} Exchange;

// Sends the request. On success the system holds one reference until `core_let_go`.
static uint32_t sys_start(Exchange *x, const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, uint32_t options);
// The reader has room again.
static void sys_more(Exchange *x);
// Ends the request, whatever state it is in. May be called more than once.
static void sys_stop(Exchange *x);
// Frees what `sys` holds, after the last reference.
static void sys_free(Exchange *x);

#ifdef _WIN32
static SRWLOCK core_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE core_changed = CONDITION_VARIABLE_INIT;
static void lock(void) { AcquireSRWLockExclusive(&core_lock); }
static void unlock(void) { ReleaseSRWLockExclusive(&core_lock); }
static void core_signal(void) { WakeConditionVariable(&core_changed); }
static uint64_t now_ms(void) { return GetTickCount64(); }
static void core_sleep(uint64_t ms) { SleepConditionVariableSRW(&core_changed, &core_lock, (DWORD)ms, 0); }
static void wipe(void *p, size_t n) { SecureZeroMemory(p, n); }
#else
#include <pthread.h>
#include <time.h>
static pthread_mutex_t core_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t core_changed = PTHREAD_COND_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&core_lock); }
static void unlock(void) { pthread_mutex_unlock(&core_lock); }
static void core_signal(void) { pthread_cond_signal(&core_changed); }
static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
static void core_sleep(uint64_t ms) {
#ifdef __APPLE__
    struct timespec t = {.tv_sec = (time_t)(ms / 1000), .tv_nsec = (long)(ms % 1000) * 1000000};
    pthread_cond_timedwait_relative_np(&core_changed, &core_lock, &t);
#else
    // The only clock an old glibc can wait on may be set by hand, so it is asked again each second.
    if (ms > 1000) ms = 1000;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    uint64_t ns = (uint64_t)t.tv_nsec + ms % 1000 * 1000000;
    t.tv_sec += (time_t)(ms / 1000 + ns / 1000000000);
    t.tv_nsec = (long)(ns % 1000000000);
    pthread_cond_timedwait(&core_changed, &core_lock, &t);
#endif
}
// Through a volatile pointer, so that the compiler cannot drop it as a dead store.
static void wipe(void *p, size_t n) {
    volatile uint8_t *at = p;
    while (n--) *at++ = 0;
}
#endif

static Exchange *table[NetSlots];
static uint64_t next_id = 1;
static char net_agent[128] = NET_AGENT;
static bool agent_locked = false;

uint32_t marrow_net_set_agent(const uint8_t *agent, size_t len) {
    if (!agent || len == 0 || len >= sizeof net_agent) return 0;
    for (size_t i = 0; i < len; i++) {
        if (agent[i] < 0x20 || agent[i] > 0x7e) return 0;
    }
    lock();
    if (agent_locked) {
        unlock();
        return 0;
    }
    memcpy(net_agent, agent, len);
    net_agent[len] = '\0';
    agent_locked = true;
    unlock();
    return 1;
}

static void wipe_free(void *p, size_t n) {
    if (!p) return;
    wipe(p, n);
    free(p);
}

static void core_let_go(Exchange *x) {
    lock();
    bool last = --x->refs == 0;
    unlock();
    if (!last) return;
    sys_free(x);
    wipe_free(x->request, x->request_len);
    wipe_free(x->head, x->head_len);
    wipe_free(x->buf, x->cap);
    wipe_free(x, sizeof *x);
}

// Under the lock.
static Exchange *core_find(uint64_t id) {
    Exchange *x = id ? table[id % NetSlots] : NULL;
    return x && x->id == id ? x : NULL;
}

// Under the lock.
static bool core_ready(const Exchange *x) {
    return x->fault != NetOk || (x->armed_body ? x->left > 0 || x->ended : x->headed);
}

// Takes `head`, which came from malloc.
static void core_head(Exchange *x, uint32_t status, char *head, size_t head_len) {
    lock();
    char *old = x->head;
    size_t old_len = x->head_len;
    x->status = status;
    x->head = head;
    x->head_len = head_len;
    x->headed = true;
    core_signal();
    unlock();
    wipe_free(old, old_len);
}

// The body is complete, or with a fault never will be. The first fault stays.
static void core_end(Exchange *x, uint32_t fault) {
    lock();
    if (!x->ended && x->fault == NetOk) {
        x->ended = fault == NetOk;
        x->fault = fault;
    }
    core_signal();
    unlock();
}

uint64_t marrow_net_start(const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, const uint8_t *body, size_t body_len,
                          uint64_t timeout_ms, uint32_t options, uint32_t *fault) {
    *fault = NetBroken;
    if (body_len > 0x7fffffff) {
        *fault = NetInvalid;
        return 0;
    }
    Exchange *x = calloc(1, sizeof *x);
    if (!x) return 0;
    x->refs = 1;
    x->timeout_ms = timeout_ms > 0x7fffffff ? 0x7fffffff : timeout_ms;
    x->deadline = now_ms() + x->timeout_ms;
    if (body_len) {
        // The system reads it after this call has returned.
        x->request = malloc(body_len);
        if (!x->request) {
            core_let_go(x);
            return 0;
        }
        x->request_len = body_len;
        memcpy(x->request, body, body_len);
    }

    // Listed before it is sent, so that cancelling everything reaches it. This call keeps the first
    // reference and the table gets its own.
    uint64_t id = 0;
    lock();
    agent_locked = true;
    for (int i = 0; i < NetSlots && !id; i++) {
        uint64_t at = next_id++;
        if (table[at % NetSlots]) continue;
        id = x->id = at;
        table[at % NetSlots] = x;
        x->refs++;
    }
    unlock();
    if (id) {
        *fault = sys_start(x, url, url_len, method, method_len, headers, headers_len, options);
        if (*fault != NetOk) {
            marrow_net_close(id);
            id = 0;
        } else {
            // Cancelled before there was anything to stop.
            lock();
            bool stopped = x->fault == NetCancelled;
            unlock();
            if (stopped) sys_stop(x);
        }
    }
    core_let_go(x);
    return id;
}

uint32_t marrow_net_arm(uint64_t id, uint32_t body, uint64_t *left_ms, uint32_t *fault) {
    *left_ms = 0;
    uint64_t now = now_ms();
    lock();
    Exchange *x = core_find(id);
    if (!x) {
        *fault = id && id < next_id ? NetCancelled : NetInvalid;
        unlock();
        return 1;
    }
    if (body && !x->armed) x->deadline = now + x->timeout_ms;
    x->armed_body = body != 0;
    if (!core_ready(x) && now >= x->deadline) x->fault = NetTimeout;
    x->armed = !core_ready(x);
    // Bytes that came before a fault are still good.
    *fault = body && x->left ? NetOk : x->fault;
    if (x->armed) *left_ms = x->deadline - now;
    uint32_t ready = !x->armed;
    bool forget = x->closed;
    if (forget) table[id % NetSlots] = NULL;
    unlock();
    if (forget) core_let_go(x);
    return ready;
}

uint64_t marrow_net_wait(uint64_t left_ms, uint32_t *slots, size_t cap) {
    uint64_t deadline = now_ms() + left_ms;
    uint64_t n = 0;
    lock();
    for (;;) {
        for (uint32_t i = 0; i < NetSlots && n < cap; i++) {
            if (table[i] && table[i]->armed && core_ready(table[i])) {
                table[i]->armed = false;
                slots[n++] = i;
            }
        }
        uint64_t now = now_ms();
        if (n || now >= deadline) break;
        core_sleep(deadline - now);
    }
    unlock();
    return n;
}

uint64_t marrow_net_heir(void) {
    uint64_t slot = NetSlots;
    lock();
    for (uint32_t i = 0; i < NetSlots && slot == NetSlots; i++) {
        if (table[i] && table[i]->armed) slot = i;
    }
    unlock();
    return slot;
}

uint64_t marrow_net_head(uint64_t id, uint8_t *out, size_t cap, uint32_t *status) {
    uint64_t n = 0;
    lock();
    Exchange *x = core_find(id);
    if (x && x->headed) {
        n = x->head_len;
        *status = x->status;
        size_t take = n < cap ? (size_t)n : cap;
        if (take) memcpy(out, x->head, take);
    }
    unlock();
    return n;
}

uint64_t marrow_net_read(uint64_t id, uint8_t *out, size_t cap) {
    size_t n = 0;
    bool more = false;
    lock();
    Exchange *x = core_find(id);
    if (x) {
        n = x->left < cap ? x->left : cap;
        if (n) memcpy(out, x->buf + x->start, n);
        x->start += n;
        x->left -= n;
        more = n && !x->left && !x->ended && x->fault == NetOk;
        if (more) x->refs++;
    }
    unlock();
    // Asked for now, so that it travels while the reader is busy with these.
    if (more) {
        sys_more(x);
        core_let_go(x);
    }
    return n;
}

static void core_cancel(Exchange *x) {
    core_end(x, NetCancelled);
    sys_stop(x);
}

void marrow_net_close(uint64_t id) {
    lock();
    Exchange *x = core_find(id);
    if (!x) {
        unlock();
        return;
    }
    if (!x->ended && x->fault == NetOk) x->fault = NetCancelled;
    x->closed = x->armed;
    if (x->closed) {
        x->refs++;
    } else {
        table[id % NetSlots] = NULL;
    }
    core_signal();
    unlock();
    sys_stop(x);
    core_let_go(x);
}

void marrow_net_cancel_all(void) {
    for (int i = 0; i < NetSlots; i++) {
        lock();
        Exchange *x = table[i];
        if (x) x->refs++;
        unlock();
        if (!x) continue;
        core_cancel(x);
        core_let_go(x);
    }
}

#endif