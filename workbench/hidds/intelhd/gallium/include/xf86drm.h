/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    libdrm's public interface, reduced to what the Mesa Intel (iris) driver
    uses; calls are answered by the in-process shim in libdrm/arosdrm.c.
    Uses Mesa's drm-uapi headers so the old intelhd compat headers do not
    leak their short type macros into Mesa code.
*/

#ifndef _XF86DRM_H_
#define _XF86DRM_H_

#include <drm-uapi/drm.h>

#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

typedef struct _drmVersion {
    int version_major;
    int version_minor;
    int version_patchlevel;
    int name_len;
    char *name;
    int date_len;
    char *date;
    int desc_len;
    char *desc;
} drmVersion, *drmVersionPtr;

#define DRM_BUS_PCI 0
#define DRM_NODE_PRIMARY 0
#define DRM_NODE_CONTROL 1
#define DRM_NODE_RENDER  2

typedef struct _drmPciBusInfo {
    uint16_t domain;
    uint8_t bus;
    uint8_t dev;
    uint8_t func;
} drmPciBusInfo, *drmPciBusInfoPtr;

typedef struct _drmPciDeviceInfo {
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subvendor_id;
    uint16_t subdevice_id;
    uint8_t revision_id;
} drmPciDeviceInfo, *drmPciDeviceInfoPtr;

typedef struct _drmDevice {
    char **nodes;
    int available_nodes;
    int bustype;
    union {
        drmPciBusInfoPtr pci;
        void *platform;
        void *host1x;
    } businfo;
    union {
        drmPciDeviceInfoPtr pci;
    } deviceinfo;
} drmDevice, *drmDevicePtr;

#define DRM_DEVICE_GET_PCI_REVISION (1 << 0)

extern int drmIoctl(int fd, unsigned long request, void *arg);
extern drmVersionPtr drmGetVersion(int fd);
extern void drmFreeVersion(drmVersionPtr);

extern int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device);
extern void drmFreeDevice(drmDevicePtr *device);

extern int drmPrimeHandleToFD(int fd, uint32_t handle, uint32_t flags,
                              int *prime_fd);
extern int drmPrimeFDToHandle(int fd, int prime_fd, uint32_t *handle);

#endif
