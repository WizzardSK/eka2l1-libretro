/* Switch 2 (libounce): no eventfd; creating one fails (compat.c). */
#ifndef EKA2L1_LIBOUNCE_SYS_EVENTFD_H
#define EKA2L1_LIBOUNCE_SYS_EVENTFD_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef uint64_t eventfd_t;
#define EFD_NONBLOCK 04000
#define EFD_CLOEXEC 02000000
#define EFD_SEMAPHORE 1
int eventfd(unsigned int initval, int flags);
int eventfd_read(int fd, eventfd_t *value);
int eventfd_write(int fd, eventfd_t value);
#ifdef __cplusplus
}
#endif
#endif
