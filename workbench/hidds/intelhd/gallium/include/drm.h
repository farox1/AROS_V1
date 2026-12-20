/*
    Copyright 2026, The AROS Development Team. All rights reserved.

    AROS <drm.h> shim for the Mesa Intel (iris) build.

    The AROS DRM/libdrm headers in the intelhd tree pull in the whole
    drm-compat layer, which conflicts with Mesa's own headers. Mesa's iris
    driver uses the DRM uAPI structs from include/drm-uapi, so route the
    bare <drm.h> include (e.g. from xf86drm.h) to the Mesa copy.
*/

#ifndef _DRM_H_AROS_SHIM_
#define _DRM_H_AROS_SHIM_

#include <drm-uapi/drm.h>

#endif /* _DRM_H_AROS_SHIM_ */
