/*
    Copyright (C) 2026, The AROS Development Team. All rights reserved.

    AROS winsys entry point for the Mesa "iris" (Intel Gen8+) Gallium driver.
    Builds the driconf option table (normally supplied by pipe-loader) and
    hands the in-process DRM token fd straight to iris_screen_create().
*/

#include <aros/debug.h>

#include "util/macros.h"
#include "util/driconf.h"
#include "util/xmlconfig.h"

#include "iris_drm_public.h"
#include "iris/iris_screen.h"
#include "pipe/p_screen.h"

static const driOptionDescription iris_aros_driconf[] = {
#include "pipe-loader/driinfo_gallium.h"
#include "iris/driinfo_iris.h"
};

struct pipe_screen *
iris_drm_screen_create(int fd, const struct pipe_screen_config *config)
{
    static driOptionCache info;
    static BOOL info_ready;
    struct pipe_screen_config cfg;
    driOptionCache *cache;

    D(bug("[iris:winsys] %s(fd=%d)\n", __func__, fd));

    if (!info_ready)
    {
        driParseOptionInfo(&info, iris_aros_driconf,
                           ARRAY_SIZE(iris_aros_driconf));
        info_ready = TRUE;
    }

    /* iris_screen_create() calls driParseConfigFiles(), which initialises
     * this cache from the option info and the (absent) drirc files. */
    cache = calloc(1, sizeof(*cache));
    if (!cache)
        return NULL;

    cfg.driver_name_is_inferred = TRUE;
    cfg.options = cache;
    cfg.options_info = &info;

    return iris_screen_create(fd, &cfg);
}
