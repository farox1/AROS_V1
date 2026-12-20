/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Small AROS compatibility shims for the Mesa "iris" Gallium driver build.
    Provides glibc/libdrm symbols that Mesa Intel code needs and AROS does
    not supply, and routes ioctl() to the in-process AROS DRM layer.
*/

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/types.h>

#include <aros/debug.h>
#include <poll.h>
#include <drm-uapi/i915_drm.h>
#include <xf86drm.h>

/* ---- ioctl routing ------------------------------------------------------ */

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    void *arg;
    int ret;

    va_start(ap, request);
    arg = va_arg(ap, void *);
    va_end(ap);

    errno = 0;
    ret = drmIoctl(fd, request, arg);
    return ret;
}

/* ---- libc gaps ---------------------------------------------------------- */

int getpagesize(void)
{
    return 4096;
}

void *memmem(const void *haystack, size_t haystacklen,
             const void *needle, size_t needlelen)
{
    const unsigned char *h = haystack;
    const unsigned char *n = needle;
    size_t i;

    if (needlelen == 0)
        return (void *)haystack;
    if (haystacklen < needlelen)
        return NULL;

    for (i = 0; i <= haystacklen - needlelen; i++)
    {
        if (h[i] == n[0] && memcmp(&h[i], n, needlelen) == 0)
            return (void *)&h[i];
    }
    return NULL;
}

/* Device number helpers (glibc sys/sysmacros.h). Only used by the OA perf
 * path; any stable mapping is fine. */
unsigned int major(unsigned int dev)
{
    return (dev >> 8) & 0xfff;
}

unsigned int minor(unsigned int dev)
{
    return (dev & 0xff) | ((dev >> 12) & 0xfff00);
}

/* ---- libdrm dma-buf (unsupported on AROS) ------------------------------- */

int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags, int *prime_fd)
{
    (void)fd; (void)handle; (void)flags; (void)prime_fd;
    return -1;
}

int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle)
{
    (void)fd; (void)prime_fd; (void)handle;
    return -1;
}

int mkfifoat(int dirfd, const char *pathname, mode_t mode)
{
    (void)dirfd; (void)pathname; (void)mode;
    errno = ENOSYS;
    return -1;
}

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           off_t offset)
{
    (void)addr; (void)length; (void)prot; (void)flags; (void)fd; (void)offset;
    errno = ENOSYS;
    return (void *)-1;
}

int munmap(void *addr, size_t length)
{
    (void)addr; (void)length;
    return 0;
}

int poll(struct pollfd *fds, unsigned long nfds, int timeout)
{
    (void)fds; (void)nfds; (void)timeout;
    return 0;
}

int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device)
{
    drmDevice *dev;
    drmPciBusInfo *bus;
    drmPciDeviceInfo *pci;
    struct drm_i915_getparam gp;
    int devid = 0, rev = 0;

    (void)flags;

    if (!device)
        return -1;

    gp.param = I915_PARAM_CHIPSET_ID;
    gp.value = &devid;
    if (drmIoctl(fd, DRM_IOCTL_I915_GETPARAM, &gp) != 0)
        return -1;
    gp.param = I915_PARAM_REVISION;
    gp.value = &rev;
    if (drmIoctl(fd, DRM_IOCTL_I915_GETPARAM, &gp) != 0)
        rev = 0;

    dev = calloc(1, sizeof(*dev));
    bus = calloc(1, sizeof(*bus));
    pci = calloc(1, sizeof(*pci));
    if (!dev || !bus || !pci)
    {
        free(dev); free(bus); free(pci);
        return -1;
    }
    dev->nodes = calloc(DRM_NODE_RENDER + 1, sizeof(char *));
    if (!dev->nodes)
    {
        free(dev); free(bus); free(pci);
        return -1;
    }
    dev->available_nodes = 1 << DRM_NODE_RENDER;
    dev->bustype = DRM_BUS_PCI;
    bus->domain = 0;
    bus->bus = 0;
    bus->dev = 0;
    bus->func = 0;
    pci->vendor_id = 0x8086;
    pci->device_id = (uint16_t)devid;
    pci->subvendor_id = 0;
    pci->subdevice_id = 0;
    pci->revision_id = (uint8_t)rev;
    dev->businfo.pci = bus;
    dev->deviceinfo.pci = pci;
    *device = dev;
    return 0;
}

void drmFreeDevice(drmDevicePtr *device)
{
    if (!device || !*device)
        return;
    free((*device)->nodes);
    free((*device)->businfo.pci);
    free((*device)->deviceinfo.pci);
    free(*device);
    *device = NULL;
}
