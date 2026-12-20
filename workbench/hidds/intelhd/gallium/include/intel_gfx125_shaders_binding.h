/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    AROS stub for Mesa's generated intel_gfx125_shaders_binding.h.
    Generated indirect draws are disabled on AROS (no host clang/mesa_clc),
    so the shader builder is never executed; the symbol only satisfies the
    indirect-draw generation code path.
*/

#ifndef INTEL_GFX125_SHADERS_BINDING_H
#define INTEL_GFX125_SHADERS_BINDING_H

#include "compiler/nir/nir_builder.h"

static inline void
gfx125_libiris_write_draw(nir_builder *b, nir_def *dst_base, nir_def *indirect_base,
                   nir_def *draw_id_base, nir_def *indirect_stride,
                   nir_def *indirect_draw_count, nir_def *draw_base,
                   nir_def *max_draw_count, nir_def *flags,
                   nir_def *ring_count, nir_def *gen_addr,
                   nir_def *end_addr, nir_def *item_idx)
{
    (void)b; (void)dst_base; (void)indirect_base; (void)draw_id_base;
    (void)indirect_stride; (void)indirect_draw_count; (void)draw_base;
    (void)max_draw_count; (void)flags; (void)ring_count; (void)gen_addr;
    (void)end_addr; (void)item_idx;
}

#endif
