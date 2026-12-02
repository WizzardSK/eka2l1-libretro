/*
 * Switch 2 (libounce): the functions behind include/ and compat.h that
 * libounce doesn't have. mmap gives anonymous memory only (no protection,
 * nothing executable); file mappings are read into memory.
 */
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/wait.h>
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

/* No users, processes, signals or terminals there: each fails as on a
 * system that refuses it, or does nothing */
uid_t geteuid(void) { return 0; }
pid_t getppid(void) { return 1; }
int setuid(uid_t u) { (void)u; return 0; }
int setgid(gid_t g) { (void)g; return 0; }
int setgroups(size_t n, const gid_t *l) { (void)n; (void)l; return 0; }
pid_t setsid(void) { errno = EPERM; return -1; }
int chown(const char *p, uid_t u, gid_t g) { (void)p; (void)u; (void)g; return 0; }
int fchown(int fd, uid_t u, gid_t g) { (void)fd; (void)u; (void)g; return 0; }
int lchown(const char *p, uid_t u, gid_t g) { (void)p; (void)u; (void)g; return 0; }
int execvp(const char *f, char *const argv[]) { (void)f; (void)argv; errno = ENOSYS; return -1; }
pid_t waitpid(pid_t pid, int *st, int opt) { (void)pid; (void)st; (void)opt; errno = ECHILD; return -1; }
int pipe(int fds[2]) { (void)fds; errno = ENOSYS; return -1; }
int getpagesize(void) { return 4096; }
int getpwuid_r(uid_t u, struct passwd *pw, char *buf, size_t len, struct passwd **res) { (void)u; (void)pw; (void)buf; (void)len; *res = 0; return ENOENT; }
int getrusage(int who, struct rusage *ru) { (void)who; memset(ru, 0, sizeof(*ru)); return 0; }
int pthread_setname_np(pthread_t t, const char *n) { (void)t; (void)n; return 0; }
int pthread_sigmask(int how, const sigset_t *set, sigset_t *old) { (void)how; (void)set; if (old) memset(old, 0, sizeof(*old)); return 0; }
int sigprocmask(int how, const sigset_t *set, sigset_t *old) { (void)how; (void)set; if (old) memset(old, 0, sizeof(*old)); return 0; }
int sigaction(int sig, const struct sigaction *act, struct sigaction *old) { (void)sig; (void)act; if (old) memset(old, 0, sizeof(*old)); return 0; }
char *ptsname(int fd) { (void)fd; errno = ENOSYS; return 0; }
int ttyname_r(int fd, char *buf, size_t len) { (void)fd; (void)buf; (void)len; return ENOTTY; }
void cfmakeraw(struct termios *t) { (void)t; }
long sysconf(int name)
{
#ifdef _SC_NPROCESSORS_ONLN
	if (name == _SC_NPROCESSORS_ONLN) return 4;
#endif
#ifdef _SC_NPROCESSORS_CONF
	if (name == _SC_NPROCESSORS_CONF) return 4;
#endif
#ifdef _SC_PAGESIZE
	if (name == _SC_PAGESIZE) return 4096;
#endif
	errno = EINVAL;
	return -1;
}
ssize_t pread(int fd, void *buf, size_t n, off_t off)
{
	off_t cur = lseek(fd, 0, SEEK_CUR);
	if (lseek(fd, off, SEEK_SET) < 0) return -1;
	ssize_t r = read(fd, buf, n);
	lseek(fd, cur, SEEK_SET);
	return r;
}
ssize_t pwrite(int fd, const void *buf, size_t n, off_t off)
{
	off_t cur = lseek(fd, 0, SEEK_CUR);
	if (lseek(fd, off, SEEK_SET) < 0) return -1;
	ssize_t r = write(fd, buf, n);
	lseek(fd, cur, SEEK_SET);
	return r;
}

/* libarchive's external filter programs: none */
int __archive_create_child(const char *cmd, int *in, int *out, pid_t *child) { (void)cmd; (void)in; (void)out; (void)child; return -25; }
void __archive_check_child(int in, int out) { (void)in; (void)out; }

/* libuv's system queries that its portable files leave out */
int uv_cpu_info(void **infos, int *count) { *infos = 0; *count = 0; return -ENOSYS; }
int uv_exepath(char *buf, size_t *size) { (void)buf; (void)size; return -ENOSYS; }
uint64_t uv_get_total_memory(void) { return 0; }
uint64_t uv_get_constrained_memory(void) { return 0; }
void uv_loadavg(double avg[3]) { avg[0] = avg[1] = avg[2] = 0; }
int uv_uptime(double *up) { *up = 0; return 0; }
