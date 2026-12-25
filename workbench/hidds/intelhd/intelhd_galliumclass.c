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
#include <proto/layers.h>
#include <proto/alib.h>
#include <proto/cybergraphics.h>

#include <cybergraphx/cybergraphics.h>
#include <graphics/rastport.h>
#include <graphics/rpattr.h>
#include <hidd/gfx.h>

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
        intelhd_ring_wait_3d(carddata);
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

    intelhd_ring_wait_3d(&SD(cl)->carddata);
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

static ULONG present_count;
static struct {
    struct Task *task;
    UQUAD last_us;
} pace[16];
static ULONG pace_next;

/* Decide whether this task may copy/update the display now.  With do_sleep
 * the submitting app is throttled as before (used by the per-rect fallback);
 * without it the app keeps rendering at full speed and only display updates
 * are paced (used by DisplayResourceRP). */
static BOOL IntelHD_PresentPace(BOOL do_sleep)
{
    struct Task *task;
    UQUAD now;
    ULONG interval_us, i, slot = 16;

    interval_us = intelhd_present_interval_us();
    if (!interval_us)
        return TRUE;

    task = FindTask(NULL);
    now = intelhd_gettime_us();
    if (!now)
        return TRUE;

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

    if (pace[slot].last_us &&
        (now - pace[slot].last_us) < (UQUAD)interval_us)
    {
        if (!do_sleep)
            return FALSE;
        intelhd_sleep_us(task, (UQUAD)interval_us - (now - pace[slot].last_us));
        now = intelhd_gettime_us();
    }
    pace[slot].last_us = now;
    return TRUE;
}

static void IntelHD_PresentRect(struct iris_resource *res, APTR bitmap,
    ULONG srcx, ULONG srcy, ULONG dstx, ULONG dsty, ULONG width, ULONG height)
{
    struct iris_bo *bo;
    APTR map;
    UBYTE *base;
    ULONG pitch, bytes, row, pixfmt, first_word = 0;
    struct RastPort rp;

    if (!res || !res->bo || !bitmap || !width || !height)
        return;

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
    bytes = width * 4;
    pixfmt = RECTFMT_BGRA32;

    if (res->base.b.format == PIPE_FORMAT_B5G6R5_UNORM)
    {
        bytes = width * 2;
        pixfmt = RECTFMT_RGB16PC;
    }

    /* GPU->CPU coherency for the presented rectangle. */
    {
        UBYTE *first = base + srcy * pitch + srcx * (bytes / width);

        if (bytes && pitch == bytes)
        {
            IntelHD_ClflushRange(first, bytes * height);
        }
        else
        {
            for (row = 0; row < height; row++)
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
            (unsigned long)srcx, (unsigned long)srcy,
            (unsigned long)dstx, (unsigned long)dsty,
            (unsigned long)width, (unsigned long)height,
            map, (unsigned long)first_word);
    }
    present_count++;

    InitRastPort(&rp);
    rp.BitMap = bitmap;
    WritePixelArray(base, srcx, srcy, pitch, &rp,
                    dstx, dsty, width, height, pixfmt);
}

VOID METHOD(IntelHDGallium, Hidd_Gallium, DisplayResource)
{
    struct iris_resource *res = (struct iris_resource *)msg->resource;

    if (!res || !res->bo || !msg->bitmap || !msg->width || !msg->height)
        return;

    /* Fallback path: copy to the window bitmap at a paced rate and throttle
     * the app as well so the compositor is not flooded. */
    if (!IntelHD_PresentPace(TRUE))
        return;

    intelhd_ring_wait_3d(&SD(cl)->carddata);
    IntelHD_PresentRect(res, msg->bitmap, msg->srcx, msg->srcy,
        msg->dstx, msg->dsty, msg->width, msg->height);
}

static BOOL IntelHD_ClipAxis(LONG *src, LONG *dest, LONG *size,
    LONG lo, LONG hi)
{
    QUAD start = *dest;
    QUAD end = start + *size;
    QUAD source = *src;

    if (start < lo)
    {
        source += lo - start;
        start = lo;
    }
    if (end > hi + 1)
        end = hi + 1;
    if (end <= start || source > 0x7fffffff)
        return FALSE;

    *src = source;
    *dest = start;
    *size = end - start;
    return TRUE;
}

/* Whole-window present.  The app renders at full speed; only the copy into
 * the window bitmap and the compositor UpdateRect are limited to the
 * configured display rate.  This avoids the ABIv1 compositor stall when a GL
 * app presents thousands of frames per second without slowing the app down. */
IPTR METHOD(IntelHDGallium, Hidd_Gallium, DisplayResourceRP)
{
    struct pHidd_Gallium_DisplayResourceRP *rpmsg =
        (struct pHidd_Gallium_DisplayResourceRP *)msg;
    struct iris_resource *res = (struct iris_resource *)rpmsg->resource;
    struct RastPort *destRP = rpmsg->rastport;
    struct Layer *L;
    struct Rectangle renderable, result;
    struct Rectangle *clip = NULL;
    IPTR flags = 0;
    struct TagItem tags[] = {
        { RPTAG_ClipRectangle, (IPTR)&clip },
        { RPTAG_ClipRectangleFlags, (IPTR)&flags },
        { TAG_DONE }
    };
    struct ClipRect *CR;
    LONG xSrc, ySrc, xDest, yDest, xSize, ySize;
    LONG left, top, right, bottom;
    BOOL copied = FALSE;

    if (!res || !res->bo || !destRP || !(L = destRP->Layer) ||
        rpmsg->width <= 0 || rpmsg->height <= 0)
        return TRUE;

    if (!IsLayerVisible(L))
        return TRUE;

    /* Too early: let the app continue rendering without taking the layer
     * lock, touching the bitmap or updating the compositor.  The latest frame
     * is shown at the next paced present. */
    if (!IntelHD_PresentPace(FALSE))
    {
        ULONG yield_us = intelhd_render_yield_us();

        if (yield_us)
            intelhd_sleep_us(FindTask(NULL), yield_us);
        return TRUE;
    }

    xSrc = rpmsg->srcx;
    ySrc = rpmsg->srcy;
    xDest = rpmsg->dstx;
    yDest = rpmsg->dsty;
    xSize = rpmsg->width;
    ySize = rpmsg->height;

    LockLayerRom(L);

    /* Same RastPort clip / layer bounds clipping as BltPipeResourceRastPort. */
    left = 0;
    top = 0;
    right = L->bounds.MaxX - L->bounds.MinX;
    bottom = L->bounds.MaxY - L->bounds.MinY;
    GetRPAttrsA(destRP, tags);
    if (clip)
    {
        LONG x = clip->MaxX;
        LONG y = clip->MaxY;

        if (flags & RPCRF_RELRIGHT)
            x += right;
        if (flags & RPCRF_RELBOTTOM)
            y += bottom;
        if (clip->MinX > left)
            left = clip->MinX;
        if (clip->MinY > top)
            top = clip->MinY;
        if (x < right)
            right = x;
        if (y < bottom)
            bottom = y;
    }
    if (!IntelHD_ClipAxis(&xSrc, &xDest, &xSize, left, right) ||
        !IntelHD_ClipAxis(&ySrc, &yDest, &ySize, top, bottom))
    {
        UnlockLayerRom(L);
        return TRUE;
    }

    intelhd_ring_wait_3d(&SD(cl)->carddata);

    renderable.MinX = L->bounds.MinX + xDest;
    renderable.MaxX = L->bounds.MinX + xDest + xSize - 1;
    renderable.MinY = L->bounds.MinY + yDest;
    renderable.MaxY = L->bounds.MinY + yDest + ySize - 1;

    for (CR = L->ClipRect; CR; CR = CR->Next)
    {
        if (CR->lobs)
            continue;
        if (!AndRectRect(&renderable, &CR->bounds, &result))
            continue;

        IntelHD_PresentRect(res, destRP->BitMap,
            xSrc + result.MinX - L->bounds.MinX - xDest,
            ySrc + result.MinY - L->bounds.MinY - yDest,
            result.MinX, result.MinY,
            result.MaxX - result.MinX + 1,
            result.MaxY - result.MinY + 1);
        copied = TRUE;
    }

    if (copied)
    {
        OOP_Object *bm = HIDD_BM_OBJ(destRP->BitMap);
        IPTR display = 0;
        WORD x = renderable.MinX;
        WORD y = renderable.MinY;
        UWORD w = renderable.MaxX - renderable.MinX + 1;
        UWORD h = renderable.MaxY - renderable.MinY + 1;

        OOP_GetAttr(bm, SD(cl)->bitMapAttrBase + aoHidd_BitMap_Display, &display);
        if (display)
            HIDD_Display_UpdateRect((OOP_Object *)display, bm, x, y, w, h);
        else
        {
            struct pHidd_BitMap_UpdateRect urmsg = {
                .mID = OOP_GetMethodID((STRPTR)"hidd.gfx.bitmap", moHidd_BitMap_UpdateRect),
                .x = x, .y = y, .width = w, .height = h
            };
            OOP_DoMethod(bm, (OOP_Msg)&urmsg);
        }
    }

    UnlockLayerRom(L);
    return TRUE;
}
