/* Forced into every source of the Switch 2 (libounce) build: what newlib
 * leaves out or names otherwise, for EKA2L1 and its libraries. */
#ifndef EKA2L1_LIBOUNCE_COMPAT_H
#define EKA2L1_LIBOUNCE_COMPAT_H
#ifndef EKA2L1_NO_COMPAT
#include <sys/types.h>
#include <sys/socket.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <fcntl.h>
#include <signal.h>
#include <limits.h>
#include <netinet/in.h>
#include <arpa/inet.h>
/* newlib's BSD name for O_SYNC, an enum member in uvw (FSYNC = UV_FS_FSYNC) */
#undef FSYNC

/* newlib's struct tm has neither: times are UTC there */
#define tm_gmtoff tm_isdst * 0
#define tm_zone tm_isdst * 0 + (const char *)0
/* newlib's name for it */
#define timezone _timezone
#define fwrite_unlocked fwrite
/* newlib's off_t and struct stat are 64-bit already */
#define stat64 stat
#define fstat64 fstat
#define lstat64 lstat
#ifndef SSIZE_MAX
#define SSIZE_MAX LONG_MAX
#endif
#ifndef SA_RESETHAND
#define SA_RESETHAND 0x80000000
#endif
#ifndef IP_ADD_MEMBERSHIP
#define IP_ADD_MEMBERSHIP 35
#define IP_DROP_MEMBERSHIP 36
struct ip_mreq {
	struct in_addr imr_multiaddr;
	struct in_addr imr_interface;
};
#endif
#ifndef IPV6_ADD_MEMBERSHIP
#define IPV6_ADD_MEMBERSHIP 20
#define IPV6_DROP_MEMBERSHIP 21
struct ipv6_mreq {
	struct in6_addr ipv6mr_multiaddr;
	unsigned int ipv6mr_interface;
};
#endif
#ifndef PRIO_PROCESS
#define PRIO_PROCESS 0
#endif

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
#endif /* EKA2L1_NO_COMPAT */
#endif
