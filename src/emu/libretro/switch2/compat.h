/* Forced into every source of the Switch 2 (libounce) build: what newlib
 * leaves out or names otherwise, for EKA2L1 and its libraries. */
#ifndef EKA2L1_LIBOUNCE_COMPAT_H
#define EKA2L1_LIBOUNCE_COMPAT_H
#include <sys/types.h>
#include <sys/socket.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
/* newlib's BSD name for O_SYNC, an enum member in uvw (FSYNC = UV_FS_FSYNC) */
#undef FSYNC

/* newlib's struct tm has neither: times are UTC there */
#define tm_gmtoff tm_isdst * 0
#define tm_zone tm_isdst * 0
/* newlib's name for it */
#define timezone _timezone
#define fwrite_unlocked fwrite

#ifdef __cplusplus
extern "C" {
#endif
/* no thread priorities: threads keep the one they start with */
struct sched_param;
static inline int pthread_getschedparam(pthread_t t, int *p, struct sched_param *s) { (void)t; (void)p; (void)s; return ENOSYS; }
static inline int pthread_setschedparam(pthread_t t, int p, const struct sched_param *s) { (void)t; (void)p; (void)s; return ENOSYS; }
static inline int sched_get_priority_min(int p) { (void)p; return 0; }
static inline int sched_get_priority_max(int p) { (void)p; return 0; }
/* no network interfaces by name */
static inline unsigned int if_nametoindex(const char *n) { (void)n; return 0; }
static inline char *if_indextoname(unsigned int i, char *n) { (void)i; (void)n; errno = ENXIO; return 0; }
int fchdir(int fd);
#ifdef __cplusplus
}
#endif
#endif
