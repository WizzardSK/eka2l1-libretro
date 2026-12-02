/*
 * Switch 2 (libounce): the functions behind include/ and compat.h that
 * libounce doesn't have. mmap gives anonymous memory only (no protection,
 * nothing executable); file mappings are read into memory.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/statfs.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	(void)addr; (void)prot;
	if (!len) { errno = EINVAL; return MAP_FAILED; }
	size_t size = (len + 4095) & ~(size_t)4095;
	void *p = aligned_alloc(4096, size);
	if (!p) { errno = ENOMEM; return MAP_FAILED; }
	memset(p, 0, size);
	if (!(flags & MAP_ANONYMOUS) && fd >= 0) {
		if (lseek(fd, off, SEEK_SET) < 0) { free(p); return MAP_FAILED; }
		size_t got = 0;
		while (got < len) {
			ssize_t r = read(fd, (char *)p + got, len - got);
			if (r <= 0) break;
			got += (size_t)r;
		}
	}
	return p;
}

int munmap(void *addr, size_t len) { (void)len; free(addr); return 0; }
int mprotect(void *addr, size_t len, int prot) { (void)addr; (void)len; (void)prot; return 0; }

int fchdir(int fd) { (void)fd; errno = ENOSYS; return -1; }

ssize_t readv(int fd, const struct iovec *iov, int n)
{
	ssize_t total = 0;
	for (int i = 0; i < n; i++) {
		ssize_t r = read(fd, iov[i].iov_base, iov[i].iov_len);
		if (r < 0) return total ? total : r;
		total += r;
		if ((size_t)r < iov[i].iov_len) break;
	}
	return total;
}

ssize_t writev(int fd, const struct iovec *iov, int n)
{
	ssize_t total = 0;
	for (int i = 0; i < n; i++) {
		ssize_t r = write(fd, iov[i].iov_base, iov[i].iov_len);
		if (r < 0) return total ? total : r;
		total += r;
	}
	return total;
}

int tcgetattr(int fd, struct termios *t) { (void)fd; (void)t; errno = ENOTTY; return -1; }
int tcsetattr(int fd, int a, const struct termios *t) { (void)fd; (void)a; (void)t; errno = ENOTTY; return -1; }
int tcflush(int fd, int q) { (void)fd; (void)q; errno = ENOTTY; return -1; }
int cfsetispeed(struct termios *t, speed_t s) { (void)t; (void)s; return 0; }
int cfsetospeed(struct termios *t, speed_t s) { (void)t; (void)s; return 0; }

/* mbedtls (mbedtls_config.h): milliseconds of a monotonic clock */
long long mbedtls_ms_time(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int eventfd(unsigned int initval, int flags) { (void)initval; (void)flags; errno = ENOSYS; return -1; }
int eventfd_read(int fd, eventfd_t *value) { (void)fd; (void)value; errno = ENOSYS; return -1; }
int eventfd_write(int fd, eventfd_t value) { (void)fd; (void)value; errno = ENOSYS; return -1; }
int statfs(const char *path, struct statfs *buf) { (void)path; (void)buf; errno = ENOSYS; return -1; }
int uname(struct utsname *buf)
{
	snprintf(buf->sysname, sizeof(buf->sysname), "Horizon");
	snprintf(buf->nodename, sizeof(buf->nodename), "switch2");
	snprintf(buf->release, sizeof(buf->release), "2");
	snprintf(buf->version, sizeof(buf->version), "libounce");
	snprintf(buf->machine, sizeof(buf->machine), "aarch64");
	return 0;
}

int getpriority(int which, id_t who) { (void)which; (void)who; return 0; }
int setpriority(int which, id_t who, int prio) { (void)which; (void)who; (void)prio; errno = EPERM; return -1; }
