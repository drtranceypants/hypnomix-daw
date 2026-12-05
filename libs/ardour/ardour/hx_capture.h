/*
 * Copyright (C) 2026 Hypnomix
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef __ardour_hx_capture_h__
#define __ardour_hx_capture_h__

#include "ardour/libardour_visibility.h"

namespace ARDOUR {

/* Hypnomix: newly recorded audio regions get Ardour's short default fades
 * (true, the default) or are recorded with their fades switched off (the
 * app's "Create Fades on Clip Edges" turned off). Process-wide and not saved
 * in the session: the app sets it again (session_set_record_format) on every
 * load. */
LIBARDOUR_API extern bool hx_capture_region_fades;

}

#endif /* __ardour_hx_capture_h__ */
