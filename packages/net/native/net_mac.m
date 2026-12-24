// net_wire.h over NSURLSession. Built with ARC, except that a task kept in the shared C struct is
// retained by hand.
#import <Foundation/Foundation.h>
#include <stdbool.h>

typedef struct {
    // An NSURLSessionDataTask, retained.
    void *task;
    bool suspended;
    bool bodiless;
    // Checked here too, in case a connection that was cut looks like the end of the body.
    bool counted;
    int64_t promised;
    int64_t got;
} Sys;

#include "net_core.h"

// A reader that falls this far behind makes the server wait.
enum { BufferMax = 512 * 1024 };

static NSURLSession *session;

static uint32_t fault_of(NSError *error) {
    if (!error) return NetOk;
    if (![error.domain isEqualToString:NSURLErrorDomain]) return NetBroken;
    switch (error.code) {
    case NSURLErrorTimedOut:
        return NetTimeout;
    case NSURLErrorCannotFindHost:
    case NSURLErrorDNSLookupFailed:
    case NSURLErrorCannotConnectToHost:
    case NSURLErrorNotConnectedToInternet:
    case NSURLErrorInternationalRoamingOff:
    case NSURLErrorDataNotAllowed:
        return NetOffline;
    case NSURLErrorSecureConnectionFailed:
    case NSURLErrorServerCertificateHasBadDate:
    case NSURLErrorServerCertificateUntrusted:
    case NSURLErrorServerCertificateHasUnknownRoot:
    case NSURLErrorServerCertificateNotYetValid:
    case NSURLErrorClientCertificateRejected:
    case NSURLErrorClientCertificateRequired:
        return NetUntrusted;
    case NSURLErrorCancelled:
        return NetCancelled;
    case NSURLErrorBadURL:
    case NSURLErrorUnsupportedURL:
    case NSURLErrorAppTransportSecurityRequiresSecureConnection:
        return NetInvalid;
    default:
        return NetBroken;
    }
}

// An exchange as an object, so that a dictionary can hold it.
@interface NetExchange : NSObject
@property(nonatomic, assign) Exchange *at;
@end
@implementation NetExchange
@end

@interface NetDelegate : NSObject <NSURLSessionDataDelegate>
@property(nonatomic, strong) NSMutableDictionary<NSNumber *, NetExchange *> *running;
@end

@implementation NetDelegate

// `running` is guarded by itself. Its entry holds the system's reference until the last callback.
- (Exchange *)exchangeOf:(NSURLSessionTask *)task {
    @synchronized(self.running) {
        return self.running[@(task.taskIdentifier)].at;
    }
}

- (void)URLSession:(NSURLSession *)s
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
                    newRequest:(NSURLRequest *)request
             completionHandler:(void (^)(NSURLRequest *))done {
    (void)s, (void)task, (void)response, (void)request;
    done(nil);
}

- (void)URLSession:(NSURLSession *)s
              dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))done {
    (void)s;
    Exchange *x = [self exchangeOf:task];
    if (!x || ![response isKindOfClass:NSHTTPURLResponse.class]) {
        done(NSURLSessionResponseCancel);
        return;
    }
    NSHTTPURLResponse *answer = (NSHTTPURLResponse *)response;
    NSMutableData *lines = [NSMutableData dataWithBytes:"HTTP\r\n" length:6];
    __block bool packed = false;
    [answer.allHeaderFields enumerateKeysAndObjectsUsingBlock:^(id name, id value, BOOL *stop) {
        (void)stop;
        if ([[name description] caseInsensitiveCompare:@"Content-Encoding"] == NSOrderedSame) packed = true;
        NSString *line = [NSString stringWithFormat:@"%@: %@\r\n", name, value];
        [lines appendData:[line dataUsingEncoding:NSUTF8StringEncoding]];
    }];
    char *head = malloc(lines.length);
    if (!head) {
        done(NSURLSessionResponseCancel);
        return;
    }
    memcpy(head, lines.bytes, lines.length);
    // The length of a packed body is that of its packed form, which is not seen here.
    x->sys.promised = answer.expectedContentLength;
    x->sys.counted = !packed && !x->sys.bodiless && x->sys.promised >= 0 && answer.statusCode != 204 && answer.statusCode != 304;
    core_head(x, (uint32_t)answer.statusCode, head, lines.length);
    done(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession *)s dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data {
    (void)s;
    Exchange *x = [self exchangeOf:task];
    if (!x) return;
    bool full = false;
    lock();
    x->sys.got += (int64_t)data.length;
    if (x->start) memmove(x->buf, x->buf + x->start, x->left);
    x->start = 0;
    size_t need = x->left + data.length;
    if (need > x->cap) {
        uint8_t *grown = realloc(x->buf, need);
        if (grown) {
            x->buf = grown;
            x->cap = need;
        }
    }
    if (need <= x->cap) {
        memcpy(x->buf + x->left, data.bytes, data.length);
        x->left = need;
        full = x->left > BufferMax && !x->sys.suspended;
        if (full) x->sys.suspended = true;
    } else if (x->fault == NetOk) {
        x->fault = NetBroken;
    }
    core_signal();
    // Under the lock, so that the reader's resume cannot overtake it. It does not call back.
    if (full) [task suspend];
    unlock();
}

- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    (void)s;
    Exchange *x = [self exchangeOf:task];
    if (!x) return;
    @synchronized(self.running) {
        [self.running removeObjectForKey:@(task.taskIdentifier)];
    }
    uint32_t fault = fault_of(error);
    if (fault == NetOk && x->sys.counted && x->sys.got != x->sys.promised) fault = NetBroken;
    core_end(x, fault);
    core_let_go(x);
}

@end

static NetDelegate *delegate;

static void start_session(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSURLSessionConfiguration *c = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        c.TLSMinimumSupportedProtocolVersion = tls_protocol_version_TLSv12;
        c.HTTPCookieStorage = nil;
        c.HTTPShouldSetCookies = NO;
        c.URLCache = nil;
        c.URLCredentialStorage = nil;
        c.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        c.HTTPMaximumConnectionsPerHost = 64;
        c.waitsForConnectivity = NO;
        // Without these the system would add the player's language to every request.
        c.HTTPAdditionalHeaders = @{@"User-Agent" : @NET_AGENT, @"Accept-Language" : @"en"};
        delegate = [NetDelegate new];
        delegate.running = [NSMutableDictionary new];
        session = [NSURLSession sessionWithConfiguration:c delegate:delegate delegateQueue:nil];
    });
}

static NSString *text_of(const uint8_t *bytes, size_t len) {
    return [[NSString alloc] initWithBytes:bytes length:len encoding:NSUTF8StringEncoding];
}

static uint32_t sys_start(Exchange *x, const uint8_t *url, size_t url_len, const uint8_t *method, size_t method_len,
                          const uint8_t *headers, size_t headers_len, uint32_t options) {
    @autoreleasepool {
        start_session();
        NSURL *to = [NSURL URLWithString:text_of(url, url_len) ?: @""];
        NSString *scheme = to.scheme.lowercaseString;
        bool loopback = (options & NetLoopback) && [scheme isEqualToString:@"http"] && [to.host isEqualToString:@"127.0.0.1"];
        if (!to.host.length || (![scheme isEqualToString:@"https"] && !loopback)) return NetInvalid;
        NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:to];
        request.HTTPMethod = text_of(method, method_len);
        // NSURLSession has no separate connect-only timeout; it races addresses internally and
        // fails immediately offline with waitsForConnectivity = NO.
        request.timeoutInterval = (double)x->timeout_ms / 1000.0;
        request.HTTPShouldHandleCookies = NO;
        if (x->request_len) request.HTTPBody = [NSData dataWithBytes:x->request length:x->request_len];
        for (NSString *line in [text_of(headers, headers_len) componentsSeparatedByString:@"\r\n"]) {
            NSRange colon = [line rangeOfString:@": "];
            if (colon.location == NSNotFound) continue;
            [request addValue:[line substringFromIndex:NSMaxRange(colon)] forHTTPHeaderField:[line substringToIndex:colon.location]];
        }
        x->sys.bodiless = [request.HTTPMethod isEqualToString:@"HEAD"];
        NSURLSessionDataTask *task = [session dataTaskWithRequest:request];
        NetExchange *entry = [NetExchange new];
        entry.at = x;
        lock();
        x->refs++;
        x->sys.task = (void *)CFBridgingRetain(task);
        unlock();
        @synchronized(delegate.running) {
            delegate.running[@(task.taskIdentifier)] = entry;
        }
        [task resume];
        return NetOk;
    }
}

static void sys_more(Exchange *x) {
    lock();
    bool resume = x->sys.suspended;
    x->sys.suspended = false;
    if (resume) [(__bridge NSURLSessionDataTask *)x->sys.task resume];
    unlock();
}

static void sys_stop(Exchange *x) {
    // Ends in didCompleteWithError like any other, also when the task is suspended.
    @autoreleasepool {
        [(__bridge NSURLSessionDataTask *)x->sys.task cancel];
    }
}

static void sys_free(Exchange *x) {
    if (x->sys.task) CFRelease(x->sys.task);
}