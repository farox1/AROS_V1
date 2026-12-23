/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.
*/

#include <exec/tasks.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>
#include <devices/timer.h>

/*
    The purpose of this file is to provide implementation for C functions part
    of arosnixc.library in code where one does not want to use this library.
*/

struct timezone;

static struct MsgPort *timerport;
static struct timerequest *timereq;

BOOL intelhd_timer_init(void)
{
    if (timereq)
        return TRUE;

    timerport = CreateMsgPort();
    if (!timerport)
        return FALSE;

    timereq = (struct timerequest *)CreateIORequest(timerport, sizeof(*timereq));
    if (!timereq)
    {
        DeleteMsgPort(timerport);
        timerport = NULL;
        return FALSE;
    }

    if (OpenDevice("timer.device", UNIT_VBLANK, (struct IORequest *)timereq, 0) != 0)
    {
        DeleteIORequest((struct IORequest *)timereq);
        timereq = NULL;
        DeleteMsgPort(timerport);
        timerport = NULL;
        return FALSE;
    }

    return TRUE;
}

VOID intelhd_timer_exit(void)
{
    if (timereq)
    {
        CloseDevice((struct IORequest *)timereq);
        DeleteIORequest((struct IORequest *)timereq);
        timereq = NULL;
    }

    if (timerport)
    {
        DeleteMsgPort(timerport);
        timerport = NULL;
    }
}

int gettimeofday(struct timeval *tv, struct timezone *tz)
{
    (void)tz;

    if (!tv || !timereq)
        return -1;

    #define TimerBase ((struct Device *)timereq->tr_node.io_Device)
    GetSysTime(tv);
    #undef TimerBase

    return 0;
}

UQUAD intelhd_gettime_us(void)
{
    struct timeval tv;

    if (gettimeofday(&tv, NULL) != 0)
        return 0;
    return (UQUAD)tv.tv_secs * 1000000ULL + (UQUAD)tv.tv_usec;
}

/* Per-task microsecond sleep for frame pacing. AROS Delay() has 50 Hz
 * resolution, which caps GL at ~50 fps; timer.device UNIT_MICROHZ gives
 * proper 60 Hz pacing without busy-waiting. */
struct intelhd_sleep_slot
{
    struct Task *task;
    struct MsgPort *port;
    struct timerequest *req;
};

static struct intelhd_sleep_slot intelhd_sleep_slots[8];

VOID intelhd_sleep_us(struct Task *task, UQUAD us)
{
    struct intelhd_sleep_slot *slot = NULL;
    ULONG i;

    if (!task || us == 0)
        return;

    for (i = 0; i < 8; i++)
    {
        if (intelhd_sleep_slots[i].task == task)
        {
            slot = &intelhd_sleep_slots[i];
            break;
        }
        if (!slot && intelhd_sleep_slots[i].task == NULL)
            slot = &intelhd_sleep_slots[i];
    }
    if (!slot)
        return;

    if (!slot->req)
    {
        slot->task = task;
        slot->port = CreateMsgPort();
        if (slot->port)
            slot->req = (struct timerequest *)CreateIORequest(slot->port,
                sizeof(struct timerequest));
        if (slot->req &&
            OpenDevice("timer.device", UNIT_MICROHZ,
                       (struct IORequest *)slot->req, 0) != 0)
        {
            DeleteIORequest((struct IORequest *)slot->req);
            slot->req = NULL;
        }
        if (!slot->req)
        {
            if (slot->port)
                DeleteMsgPort(slot->port);
            slot->port = NULL;
            slot->task = NULL;
            return;
        }
    }

    if (us > 1000000ULL)
        us = 1000000ULL;
    slot->req->tr_node.io_Command = TR_ADDREQUEST;
    slot->req->tr_time.tv_secs = (ULONG)(us / 1000000ULL);
    slot->req->tr_time.tv_micro = (ULONG)(us % 1000000ULL);
    DoIO((struct IORequest *)slot->req);
}
