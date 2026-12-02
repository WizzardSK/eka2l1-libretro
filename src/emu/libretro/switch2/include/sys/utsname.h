/* Switch 2 (libounce): no uname; compat.c answers with the system's name. */
#ifndef EKA2L1_LIBOUNCE_SYS_UTSNAME_H
#define EKA2L1_LIBOUNCE_SYS_UTSNAME_H
#ifdef __cplusplus
extern "C" {
#endif
struct utsname {
	char sysname[65], nodename[65], release[65], version[65], machine[65];
};
int uname(struct utsname *buf);
#ifdef __cplusplus
}
#endif
#endif
