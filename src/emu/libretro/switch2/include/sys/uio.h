/* Switch 2 (libounce): newlib has no sys/uio.h. */
#ifndef EKA2L1_LIBOUNCE_SYS_UIO_H
#define EKA2L1_LIBOUNCE_SYS_UIO_H
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif
struct iovec {
	void *iov_base;
	size_t iov_len;
};
ssize_t readv(int fd, const struct iovec *iov, int n);
ssize_t writev(int fd, const struct iovec *iov, int n);
#ifdef __cplusplus
}
#endif
#endif
