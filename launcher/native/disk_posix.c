// Available disk space for an unprivileged caller on POSIX (Linux and macOS).
#include <stdint.h>
#include <sys/statvfs.h>

int32_t marrow_disk_free_bytes(const char *path, uint64_t *avail) {
    if (!path || !avail) return 0;
    struct statvfs st;
    if (statvfs(path, &st) != 0) return 0;
    uint64_t unit = st.f_frsize ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize;
    uint64_t blocks = (uint64_t)st.f_bavail;
    if (unit != 0 && blocks > UINT64_MAX / unit) {
        *avail = UINT64_MAX;
    } else {
        *avail = blocks * unit;
    }
    return 1;
}
