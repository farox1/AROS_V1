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
static struct SignalSemaphore g_intelhd_screen_lock;
static volatile int g_intelhd_screen_lock_init;

static void IntelHD_ScreenLock(void)
{
    if (!g_intelhd_screen_lock_init)
    {
        Forbid();
        if (!g_intelhd_screen_lock_init)
        {
            InitSemaphore(&g_intelhd_screen_lock);
            g_intelhd_screen_lock_init = 1;
        }
        Permit();
    }
    ObtainSemaphore(&g_intelhd_screen_lock);
}

static void IntelHD_ScreenUnlock(void)
{
    ReleaseSemaphore(&g_intelhd_screen_lock);
}

static void IntelHD_ClflushRange(const UBYTE *p, ULONG bytes)
{
    const UBYTE *line, *end;

    if (!p || !bytes)
        return;

    line = (const UBYTE *)((IPTR)p & ~(IPTR)63);
    end  = (const UBYTE *)(((IPTR)p + bytes + 63) & ~(IPTR)63);
    for (; line < end; line += 64)
        arosdrm_clflush_stream((APTR)line);
}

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
        case aoHidd_Gallium_LinearDisplay:
            /* DisplayResource reads the colour buffer directly during present,
             * so mesa3dgl must create it linear (PIPE_BIND_LINEAR |
             * PIPE_BIND_SCANOUT) instead of letting iris pick a tiled layout. */
            *msg->storage = TRUE;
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

    /* Serialise screen creation between GL tasks, but do not hold the global
     * engine lock across iris_screen_create(): that runs the Mesa compiler/
     * disk-cache setup and can take a while, and holding globalLock there
     * blocks every 2D window/compositor operation in the meantime. */
    IntelHD_ScreenLock();
    if (g_intelhd_pipe_screens == 0)
    {
        intelhd_exec_lock();
        intelhd_ring_reset_ppgtt(carddata);
        intelhd_gt_rps_init(carddata);
        intelhd_exec_unlock();
    }
    screen = iris_drm_screen_create(carddata->fd, NULL);
    if (screen)
    {
        g_intelhd_pipe_screens++;
        intelhd_ring_set_pipe_screens(g_intelhd_pipe_screens);
    }
    IntelHD_ScreenUnlock();

    printk(KERN_DEBUG "[IntelHD:Gallium] %s: screen=%p (%lu screens)\n",
        __func__, screen, (unsigned long)g_intelhd_pipe_screens);

    return screen;
}

VOID METHOD(IntelHDGallium, Hidd_Gallium, DestroyPipeScreen)
{
    struct pipe_screen *screen = (struct pipe_screen *)msg->screen;
    BOOL last;

    bug("[IntelHD:Gallium] %s(%p)\n", __func__, screen);

    IntelHD_ScreenLock();
    if (g_intelhd_pipe_screens > 0)
        g_intelhd_pipe_screens--;
    intelhd_ring_set_pipe_screens(g_intelhd_pipe_screens);
    last = (g_intelhd_pipe_screens == 0);
    IntelHD_ScreenUnlock();

    if (screen && screen->destroy)
        screen->destroy(screen);

    if (last)
    {
        /* Restore the BIOS RPS/RC6/power-gating registers when the last GL
         * screen goes away, so a previously-run GL app leaves no persistent
         * GPU power/frequency changes behind. */
        intelhd_exec_lock();
        intelhd_gt_rps_restore(&SD(cl)->carddata);
        intelhd_exec_unlock();
    }
}

VOID METHOD(IntelHDGallium, Hidd_Gallium, DisplayResource)
{
    static ULONG present_count;
    static struct {
        struct Task *task;
        UQUAD last_us;
    } pace[16];
    static ULONG pace_next;
    struct iris_resource *res = (struct iris_resource *)msg->resource;
    struct iris_bo *bo;
    APTR map;
    UBYTE *base;
    ULONG pitch, bytes, row, off, pixfmt, first_word = 0;
    struct RastPort rp;
    struct Task *task;
    UQUAD now;
    ULONG i, slot = 16;

    if (!res || !res->bo || !msg->bitmap || !msg->width || !msg->height)
        return;

    /* The AROS compositor/2D path cannot sustain an uncapped 3D app's present
     * rate: at thousands of presents per second it holds the layer/bitmap
     * locks so often that opening another window (e.g. a Shell) stalls for
     * seconds.  Throttle the on-screen copy per presenting task to ~60 Hz;
     * the GL app keeps rendering at its own rate and the latest frame is
     * shown on the next paced present. */
    task = FindTask(NULL);
    now = intelhd_gettime_us();
    if (now)
    {
        for (i = 0; i < 16; i++)
        {
            if (pace[i].task == task)
            {
                slot = i;
                break;
            }
            if (pace[i].task == NULL && slot == 16)
                slot = i;
        }
        if (slot == 16)
        {
            slot = pace_next++ & 15;
            pace[slot].last_us = 0;
        }
        pace[slot].task = task;
        if (pace[slot].last_us && (now - pace[slot].last_us) < 16000ULL)
        {
            /* Also slow the submitting app down to ~60 Hz: returning without
             * sleeping still lets it render/submit thousands of frames per
             * second, starving the rest of the system.  Use a microsecond
             * timer so the cap is 60 fps rather than AROS Delay()'s 50 Hz. */
            intelhd_sleep_us(task, 16000ULL - (now - pace[slot].last_us));
            now = intelhd_gettime_us();
        }
        pace[slot].last_us = now;
    }

    bo = res->bo;
    map = iris_bo_map(NULL, bo, MAP_READ);
    if (!map)
    {
        printk(KERN_DEBUG "[IntelHD:Gallium] present: map failed res=%p bo=%p h=%u\n",
            res, bo, (unsigned)bo->gem_handle);
        return;
    }

    base = (UBYTE *)map + res->offset;
    pitch = res->surf.row_pitch_B;
    bytes = (ULONG)msg->width * 4;
    pixfmt = RECTFMT_BGRA32;

    if (res->base.b.format == PIPE_FORMAT_B5G6R5_UNORM)
    {
        bytes = (ULONG)msg->width * 2;
        pixfmt = RECTFMT_RGB16PC;
    }

    /* GPU->CPU coherency for the presented rectangle. */
    {
        UBYTE *first = base + (ULONG)msg->srcy * pitch +
                       (ULONG)msg->srcx * (bytes / msg->width);

        if (bytes && pitch == bytes)
        {
            IntelHD_ClflushRange(first, bytes * (ULONG)msg->height);
        }
        else
        {
            for (row = 0; row < (ULONG)msg->height; row++)
                IntelHD_ClflushRange(first + row * pitch, bytes);
        }
        __asm__ __volatile__("sfence" ::: "memory");
        __asm__ __volatile__("mfence" ::: "memory");
    }

    if (res->base.b.width0 && res->base.b.height0)
        first_word = *(volatile ULONG *)base;

    if (present_count < 8 || (present_count & 1023) == 0)
    {
        printk(KERN_DEBUG "[IntelHD:Gallium] present #%lu res=%p bo=%p h=%u size=%llu "
            "fmt=%u tiling=%u aux=%u off=%llu pitch=%lu src=%lu,%lu dst=%lu,%lu %lux%lu "
            "map=%p px=%08lx\n",
            (unsigned long)present_count, res, bo, (unsigned)bo->gem_handle,
            (unsigned long long)bo->size, (unsigned)res->base.b.format,
            (unsigned)res->surf.tiling, (unsigned)res->aux.usage,
            (unsigned long long)res->offset, (unsigned long)pitch,
            (unsigned long)msg->srcx, (unsigned long)msg->srcy,
            (unsigned long)msg->dstx, (unsigned long)msg->dsty,
            (unsigned long)msg->width, (unsigned long)msg->height,
            map, (unsigned long)first_word);
    }
    present_count++;

    InitRastPort(&rp);
    rp.BitMap = msg->bitmap;
    WritePixelArray(base, msg->srcx, msg->srcy, pitch, &rp,
                    msg->dstx, msg->dsty, msg->width, msg->height, pixfmt);
}
