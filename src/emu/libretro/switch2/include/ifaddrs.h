/* Switch 2 (libounce): no interface list. None are found, so the emulated
 * network device reports no address of its own. */
#ifndef EKA2L1_LIBOUNCE_IFADDRS_H
#define EKA2L1_LIBOUNCE_IFADDRS_H
#include <errno.h>
#include <sys/socket.h>
struct ifaddrs {
	struct ifaddrs* ifa_next;
	char* ifa_name;
	unsigned int ifa_flags;
	struct sockaddr* ifa_addr;
	struct sockaddr* ifa_netmask;
	union {
		struct sockaddr* ifu_broadaddr;
		struct sockaddr* ifu_dstaddr;
	} ifa_ifu;
	void* ifa_data;
};
#define ifa_broadaddr ifa_ifu.ifu_broadaddr
#define ifa_dstaddr ifa_ifu.ifu_dstaddr
static inline int getifaddrs(struct ifaddrs** list)
{
	*list = 0;
	errno = ENOSYS;
	return -1;
}
static inline void freeifaddrs(struct ifaddrs* list)
{
	(void)list;
}
#endif
