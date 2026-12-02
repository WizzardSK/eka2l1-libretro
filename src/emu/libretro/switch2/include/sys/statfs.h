/* Switch 2 (libounce): no statfs; it fails (compat.c). */
#ifndef EKA2L1_LIBOUNCE_SYS_STATFS_H
#define EKA2L1_LIBOUNCE_SYS_STATFS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
struct statfs {
	long f_type, f_bsize;
	uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;
	long f_namelen, f_frsize, f_flags;
};
int statfs(const char *path, struct statfs *buf);
#ifdef __cplusplus
}
#endif
#endif
