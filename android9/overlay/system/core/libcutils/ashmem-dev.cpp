/*
 * ZH960: ashmem поверх memfd.
 *
 * В ядре Linux 7.4 нет драйвера ashmem (/dev/ashmem удалён), поэтому разделяемая память Android
 * делается через memfd_create (как в Android 10+). Интерфейс <cutils/ashmem.h> не меняется:
 *  - ashmem_create_region  → memfd_create + ftruncate
 *  - ashmem_valid          → fd поддерживает запечатывание (F_GET_SEALS), т.е. это memfd
 *  - ashmem_set_prot_region→ снятие PROT_WRITE = F_SEAL_FUTURE_WRITE (ядро ≥ 5.1)
 *  - pin/unpin             → заглушки (память не вытесняется, всегда «не очищена»)
 *  - ashmem_get_size_region→ fstat
 * Дерево устройства копирует этот файл поверх system/core (scripts/a9_link.sh).
 */
#include <cutils/ashmem.h>

#define LOG_TAG "ashmem"

#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>
#include <log/log.h>

#ifndef __NR_memfd_create
#define __NR_memfd_create 385  /* arm */
#endif
#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif
#ifndef MFD_ALLOW_SEALING
#define MFD_ALLOW_SEALING 0x0002U
#endif
#ifndef F_LINUX_SPECIFIC_BASE
#define F_LINUX_SPECIFIC_BASE 1024
#endif
#ifndef F_ADD_SEALS
#define F_ADD_SEALS (F_LINUX_SPECIFIC_BASE + 9)
#define F_GET_SEALS (F_LINUX_SPECIFIC_BASE + 10)
#endif
#ifndef F_SEAL_FUTURE_WRITE
#define F_SEAL_FUTURE_WRITE 0x0010
#endif

int ashmem_valid(int fd)
{
    return TEMP_FAILURE_RETRY(fcntl(fd, F_GET_SEALS)) >= 0;
}

int ashmem_create_region(const char* name, size_t size)
{
    char buf[256] = "ashmem";
    if (name && *name) {
        snprintf(buf, sizeof(buf), "ashmem/%s", name);
    }
    int fd = syscall(__NR_memfd_create, buf, MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) {
        return fd;
    }
    if (TEMP_FAILURE_RETRY(ftruncate(fd, size)) < 0) {
        int save_errno = errno;
        close(fd);
        errno = save_errno;
        return -1;
    }
    return fd;
}

int ashmem_set_prot_region(int fd, int prot)
{
    if (!ashmem_valid(fd)) {
        errno = ENOTTY;
        return -1;
    }
    if (!(prot & PROT_WRITE)) {
        return TEMP_FAILURE_RETRY(fcntl(fd, F_ADD_SEALS, F_SEAL_FUTURE_WRITE));
    }
    return 0;
}

int ashmem_pin_region(int fd, size_t /*offset*/, size_t /*len*/)
{
    if (!ashmem_valid(fd)) {
        errno = ENOTTY;
        return -1;
    }
    return 0;  // ASHMEM_NOT_PURGED
}

int ashmem_unpin_region(int fd, size_t /*offset*/, size_t /*len*/)
{
    if (!ashmem_valid(fd)) {
        errno = ENOTTY;
        return -1;
    }
    return 0;
}

int ashmem_get_size_region(int fd)
{
    struct stat st;
    if (!ashmem_valid(fd)) {
        errno = ENOTTY;
        return -1;
    }
    if (TEMP_FAILURE_RETRY(fstat(fd, &st)) < 0) {
        return -1;
    }
    return static_cast<int>(st.st_size);
}
