/* Switch 2 (libounce): newlib has no sys/mman.h. Anonymous mappings are
 * plain zeroed memory, page aligned; there is no protection and nothing is
 * executable, so code the JIT writes goes through its own memory (dynarmic)
 * (src/emu/libretro/switch2/compat.c). */
#ifndef EKA2L1_LIBOUNCE_SYS_MMAN_H
#define EKA2L1_LIBOUNCE_SYS_MMAN_H
#include <stddef.h>
#include <sys/types.h>
#ifdef __cplusplus
extern "C" {
#endif

#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4
#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON      MAP_ANONYMOUS
#define MAP_JIT       0
#define MAP_FAILED ((void *) -1)

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int   munmap(void *addr, size_t len);
int   mprotect(void *addr, size_t len, int prot);

#ifdef __cplusplus
}
#endif
#endif
