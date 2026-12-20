/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Hand-written NIR equivalent of blorp_check_in_bounds() from
    src/intel/blorp/blorp_shaders.cl, avoiding a host clang/libclc build
    dependency for mesa_clc.
*/

#include "blorp_shaders.h"

nir_def *
blorp_check_in_bounds(nir_builder *b, nir_def *bounds_rect, nir_def *pos)
{
    nir_def *x0 = nir_channel(b, bounds_rect, 0);
    nir_def *x1 = nir_channel(b, bounds_rect, 1);
    nir_def *y0 = nir_channel(b, bounds_rect, 2);
    nir_def *y1 = nir_channel(b, bounds_rect, 3);
    nir_def *px = nir_channel(b, pos, 0);
    nir_def *py = nir_channel(b, pos, 1);

    return nir_iand(b,
                    nir_iand(b, nir_uge(b, px, x0), nir_ult(b, px, x1)),
                    nir_iand(b, nir_uge(b, py, y0), nir_ult(b, py, y1)));
}
