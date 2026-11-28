/*
 * Copyright (C) 2026 hypnomix
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#ifndef _ardour_surface_mcp_http_hx_meters_h_
#define _ardour_surface_mcp_http_hx_meters_h_

#include <cstdint>
#include <memory>
#include <string>

namespace ARDOUR
{
class PluginInsert;
class Session;
}

namespace ArdourSurface
{

/* Hypnomix: the meter stream, a WebSocket on its own loopback port and thread (so a slow MCP
 * tool call never holds it up). See README.md "Meter stream". */

struct HxMetersInfo {
	bool        running       = false;
	int         port          = 0;
	std::string token;
	double      rate_hz       = 0;
	double      block_ms      = 0;
	uint64_t    frames        = 0;   /* frames built since start */
	size_t      clients       = 0;
	size_t      taps          = 0;   /* routes measured */
	uint64_t    dropped       = 0;   /* audio frames the taps dropped (a full ring: the analysis fell behind) */
	double      cpu_percent   = 0;   /* the analysis thread's CPU over the last few seconds, % of one core */
	double      tick_ms_avg   = 0;   /* its CPU time per frame, ms */
	std::string error;
};

struct HxDeviceWatchResult {
	bool        ok       = false;
	size_t      watching = 0;
	std::string error;
};

int                 hx_meters_start (ARDOUR::Session&);
void                hx_meters_stop ();
HxMetersInfo        hx_meters_info ();
HxDeviceWatchResult hx_device_watch (std::string const& route_id, int device_index,
                                     std::shared_ptr<ARDOUR::PluginInsert> insert,
                                     bool want_spectrum, bool want_dynamics);
HxDeviceWatchResult hx_device_unwatch (std::string const& route_id, int device_index);

} // namespace ArdourSurface

#endif
