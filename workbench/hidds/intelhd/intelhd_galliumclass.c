/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    Hidd_Gallium class for the IntelHD driver - bridges the Mesa "iris"
    (Intel Gen8/Gen9) Gallium driver into the AROS graphics HIDD.
*/

#include <aros/debug.h>

#include <proto/oop.h>
#include <proto/utility.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>

#include <cybergraphx/cybergraphics.h>

#include <hidd/gallium.h>
#include <gallium/gallium.h>

#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "pipe/p_context.h"
#include "iris/iris_screen.h"
#include "iris/iris_resource.h"
#include "iris/iris_bufmgr.h"

#include "iris_drm_public.h"

#include "intelhd_intern.h"
#include <libdrm/arosdrm.h>

#undef u8
#undef u16
#undef u32
#undef u64
#undef s8
#undef s16
#undef s32
#undef s64
#undef __u8
#undef __u16
#undef __u32
#undef __u64
#undef __s8
#undef __s16
#undef __s32
#undef __s64
#undef ALIGN
#undef container_of

#undef HiddGalliumAttrBase
#define HiddGalliumAttrBase   (SD(cl)->galliumAttrBase)

static ULONG g_intelhd_pipe_screens;

OOP_Object *METHOD(IntelHDGallium, Root, New)
{
    IPTR interfaceVers;
    ULONG gen = SD(cl)->carddata.Generation;

    /* Mesa iris supports Gen8 (Broadwell, 75) and Gen9 (90/95). */
    if (!(gen == 75 || gen == 90 || gen == 95))
    {
        bug("[IntelHD:Gallium] Gen %lu is not supported by iris - using "
            "softpipe fallback for 3D\n", (unsigned long)gen);
        return NULL;
    }

    interfaceVers = GetTagData(aHidd_Gallium_InterfaceVersion, -1,
                               msg->attrList);
    if (interfaceVers != GALLIUM_INTERFACE_VERSION)
        return NULL;

    o = (OOP_Object *)OOP_DoSuperMethod(cl, o, (OOP_Msg)msg);
    return o;
}

VOID METHOD(IntelHDGallium, Root, Dispose)
{
    OOP_DoSuperMethod(cl, o, (OOP_Msg)msg);
}

VOID METHOD(IntelHDGallium, Root, Get)
{
    ULONG idx;

    if (IS_GALLIUM_ATTR(msg->attrID, idx))
    {
        switch (idx)
        {
        case aoHidd_Gallium_InterfaceVersion:
            *msg->storage = GALLIUM_INTERFACE_VERSION;
            return;
        }
    }

    OOP_DoSuperMethod(cl, o, (OOP_Msg)msg);
}

APTR METHOD(IntelHDGallium, Hidd_Gallium, CreatePipeScreen)
{
    struct IntelHDCardData *carddata = &SD(cl)->carddata;
    struct pipe_screen *screen;

    bug("[IntelHD:Gallium] %s()\n", __func__);

    LOCK_ENGINE
    if (g_intelhd_pipe_screens == 0)
    {
        intelhd_exec_lock();
        intelhd_ring_reset_ppgtt(carddata);
        intelhd_exec_unlock();
        intelhd_gt_rps_init(carddata);
    }
    screen = iris_drm_screen_create(carddata->fd, NULL);
    if (screen)
    {
        g_intelhd_pipe_screens++;
        intelhd_ring_set_pipe_screens(g_intelhd_pipe_screens);
    }
    UNLOCK_ENGINE

    bug("[IntelHD:Gallium] %s: screen=%p (%lu screens)\n",
        __func__, screen, (unsigned long)g_intelhd_pipe_screens);

    return screen;
}

VOID METHOD(IntelHDGallium, Hidd_Gallium, DestroyPipeScreen)
{
    struct pipe_screen *screen = (struct pipe_screen *)msg->screen;

    bug("[IntelHD:Gallium] %s(%p)\n", __func__, screen);

    LOCK_ENGINE
    if (g_intelhd_pipe_screens > 0)
        g_intelhd_pipe_screens--;
    intelhd_ring_set_pipe_screens(g_intelhd_pipe_screens);
    UNLOCK_ENGINE

    if (screen && screen->destroy)
        screen->destroy(screen);
}

VOID METHOD(IntelHDGallium, Hidd_Gallium, DisplayResource)
{
    struct iris_resource *res = (struct iris_resource *)msg->resource;
    struct iris_bo *bo;
    APTR map;
    UBYTE *base;
    ULONG pitch, bytes, row, off, pixfmt;
    struct RastPort rp;

    if (!res || !res->bo || !msg->bitmap || !msg->width || !msg->height)
        return;

    bo = res->bo;
    map = iris_bo_map(NULL, bo, MAP_READ);
    if (!map)
        return;

    base = (UBYTE *)map + res->offset;
    pitch = res->surf.row_pitch_B;
    bytes = (ULONG)msg->width * 4;
    pixfmt = RECTFMT_BGRA32;

    if (res->base.b.format == PIPE_FORMAT_B5G6R5_UNORM)
    {
        bytes = (ULONG)msg->width * 2;
        pixfmt = RECTFMT_RGB16;
    }

    /* GPU->CPU coherency for the presented rectangle. */
    {
        UBYTE *first = base + (ULONG)msg->srcy * pitch +
                       (ULONG)msg->srcx * (bytes / msg->width);

        if (bytes && pitch == bytes)
        {
            ULONG total = bytes * (ULONG)msg->height;
            for (off = 0; off < total; off += 64)
                arosdrm_clflush_stream(first + off);
        }
        else
        {
            for (row = 0; row < (ULONG)msg->height; row++)
            {
                UBYTE *p = first + row * pitch;
                for (off = 0; off < bytes; off += 64)
                    arosdrm_clflush_stream(p + off);
            }
        }
        __asm__ __volatile__("sfence" ::: "memory");
        __asm__ __volatile__("mfence" ::: "memory");
    }

    InitRastPort(&rp);
    rp.BitMap = msg->bitmap;
    WritePixelArray(base, msg->srcx, msg->srcy, pitch, &rp,
                    msg->dstx, msg->dsty, msg->width, msg->height, pixfmt);

    intelhd_gt_rps_idle(&SD(cl)->carddata);
}
