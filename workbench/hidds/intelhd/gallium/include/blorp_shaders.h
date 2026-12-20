/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    AROS replacement for the Mesa build-time generated blorp_shaders.h.
    Only blorp_check_in_bounds() is used by the GL blorp paths; blorp's
    OpenCL indirect-copy kernels are Vulkan-only and are not built.
*/

#ifndef BLORP_SHADERS_H
#define BLORP_SHADERS_H

#include "compiler/nir/nir_builder.h"

nir_def *blorp_check_in_bounds(nir_builder *b, nir_def *bounds_rect,
                               nir_def *pos);

#endif /* BLORP_SHADERS_H */
