// The login keychain: one generic password per item, for the service "Marrow Launcher". It opens
// only while this Mac is unlocked and is never synced to another one.

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <stdint.h>
#include <string.h>

enum { NOT_THERE = -1, REFUSED = -2, MISSING = -3, TOO_LARGE = -4, FAILED = -5 };

static int64_t status_of(OSStatus s) {
    switch (s) {
    case errSecSuccess: return 0;
    case errSecItemNotFound: return NOT_THERE;
    case errSecUserCanceled:
    case errSecAuthFailed:
    case errSecInteractionNotAllowed: return REFUSED;
    case errSecNotAvailable:
    case errSecNoDefaultKeychain: return MISSING;
    default: return FAILED;
    }
}

// What names an item. The caller releases it.
static CFMutableDictionaryRef query_of(const uint8_t *name, size_t len) {
    CFStringRef account = CFStringCreateWithBytes(NULL, name, (CFIndex)len, kCFStringEncodingUTF8, false);
    if (!account) return NULL;
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (q) {
        CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(q, kSecAttrService, CFSTR("Marrow Launcher"));
        CFDictionarySetValue(q, kSecAttrAccount, account);
    }
    CFRelease(account);
    return q;
}

int64_t marrow_secret_read(const uint8_t *name, size_t name_len, uint8_t *out, size_t cap) {
    CFMutableDictionaryRef q = query_of(name, name_len);
    if (!q) return FAILED;
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef found = NULL;
    int64_t s = status_of(SecItemCopyMatching(q, &found));
    CFRelease(q);
    if (s < 0) return s;
    if (!found) return FAILED;
    CFIndex len = CFDataGetLength((CFDataRef)found);
    if (len < 0) s = FAILED;
    else if ((size_t)len > cap) s = TOO_LARGE;
    else {
        if (len) memcpy(out, CFDataGetBytePtr((CFDataRef)found), (size_t)len);
        s = len;
    }
    CFRelease(found);
    return s;
}

int64_t marrow_secret_write(const uint8_t *name, size_t name_len, const uint8_t *data, size_t len) {
    CFMutableDictionaryRef q = query_of(name, name_len);
    CFDataRef value = CFDataCreate(NULL, data, (CFIndex)len);
    CFMutableDictionaryRef change = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int64_t s = FAILED;
    if (q && value && change) {
        CFDictionarySetValue(change, kSecValueData, value);
        s = status_of(SecItemUpdate(q, change));
        if (s == NOT_THERE) {
            CFDictionarySetValue(q, kSecValueData, value);
            CFDictionarySetValue(q, kSecAttrAccessible, kSecAttrAccessibleWhenUnlockedThisDeviceOnly);
            s = status_of(SecItemAdd(q, NULL));
        }
    }
    if (change) CFRelease(change);
    if (value) CFRelease(value);
    if (q) CFRelease(q);
    return s;
}

int64_t marrow_secret_delete(const uint8_t *name, size_t name_len) {
    CFMutableDictionaryRef q = query_of(name, name_len);
    if (!q) return FAILED;
    int64_t s = status_of(SecItemDelete(q));
    CFRelease(q);
    return s;
}
