/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Extra libc prototypes for Mesa sources built into intelhd.hidd.
*/

#ifndef AROS_COMPAT_EXTRA_H
#define AROS_COMPAT_EXTRA_H

#include <stddef.h>
#include <sys/types.h>

void *memmem(const void *haystack, size_t haystacklen,
             const void *needle, size_t needlelen);
int getpagesize(void);
int mkfifoat(int dirfd, const char *pathname, mode_t mode);
void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           off_t offset);
int munmap(void *addr, size_t length);

#endif
