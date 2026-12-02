/* Switch 2 (libounce): newlib has no sys/uio.h; readv and writev are in
 * compat.c. */
#ifndef EKA2L1_LIBOUNCE_SYS_UIO_H
#define EKA2L1_LIBOUNCE_SYS_UIO_H
#include <sys/types.h>
#include <sys/socket.h> /* struct iovec: libounce has it there */
#ifdef __cplusplus
extern "C" {
#endif
ssize_t readv(int fd, const struct iovec *iov, int n);
ssize_t writev(int fd, const struct iovec *iov, int n);
#ifdef __cplusplus
}
#endif
#endif
