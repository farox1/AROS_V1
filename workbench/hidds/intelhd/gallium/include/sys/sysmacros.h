/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.
*/

#ifndef _SYS_SYSMACROS_H_
#define _SYS_SYSMACROS_H_

#define major(dev) \
    ((unsigned int)(((unsigned long long)(dev) >> 8) & 0xfff))
#define minor(dev) \
    ((unsigned int)(((unsigned long long)(dev) & 0xff) | \
                    (((unsigned long long)(dev) >> 12) & 0xfff00)))

#endif
