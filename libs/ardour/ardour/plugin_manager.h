/*
 * Copyright (C) 2000-2013 Paul Davis <paul@linuxaudiosystems.com>
 * Copyright (C) 2005-2006 Taybin Rutkin <taybin@taybin.com>
 * Copyright (C) 2008-2011 David Robillard <d@drobilla.net>
 * Copyright (C) 2009-2011 Carl Hetherington <carl@carlh.net>
 * Copyright (C) 2014-2021 Robin Gareus <robin@gareus.org>
 * Copyright (C) 2018 Ben Loftis <ben@harrisonconsoles.com>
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
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#pragma once

#ifdef WAF_BUILD
#include "libardour-config.h"
#endif

#include <atomic>
#include <condition_variable>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <set>
#include <thread>

#include "ardour/libardour_visibility.h"
#include "ardour/types.h"
#include "ardour/plugin.h"
#include "ardour/plugin_scan_result.h"

#ifdef AUDIOUNIT_SUPPORT
class CAComponentDescription;
#endif

namespace PBD {
	class Searchpath;
}

namespace ARDOUR {

class Plugin;
class PluginInsert;

#ifdef VST3_SUPPORT
struct VST3Info;
#endif

#if (defined WINDOWS_VST_SUPPORT || defined MACVST_SUPPORT || defined LXVST_SUPPORT)
struct VST2Info;
#endif

#ifdef AUDIOUNIT_SUPPORT
struct AUv2Info;
struct AUv2DescStr;
#endif


class LIBARDOUR_API PluginManager {
public:
	static PluginManager& instance();
	static std::string auv2_scanner_bin_path;
	static std::string vst2_scanner_bin_path;
	static std::string vst3_scanner_bin_path;

	PluginManager (const PluginManager&) = delete;
	PluginManager& operator= (const PluginManager&) = delete;
	~PluginManager ();

	const ARDOUR::PluginInfoList& windows_vst_plugin_info ();
	const ARDOUR::PluginInfoList& lxvst_plugin_info ();
	const ARDOUR::PluginInfoList& mac_vst_plugin_info ();
	const ARDOUR::PluginInfoList& ladspa_plugin_info ();
	const ARDOUR::PluginInfoList& lv2_plugin_info ();
	const ARDOUR::PluginInfoList& au_plugin_info ();
	const ARDOUR::PluginInfoList& lua_plugin_info ();
	const ARDOUR::PluginInfoList& vst3_plugin_info ();

	void refresh (bool cache_only = false);
	bool refresh_formats (bool cache_only, bool do_lv2, bool do_vst2, bool do_vst3, bool do_au, bool scan_timeout = false);

	struct WatchdogBypassEntry {
		std::string id;
		std::string name;
		int64_t     elapsed_ms;
		std::string reason;
	};

	bool is_blocklisted (std::string const& id, std::string* reason = nullptr) const;
	void blocklist_add (std::string const& id, std::string const& reason);
	bool blocklist_remove (std::string const& id);
	std::map<std::string, std::string> blocklist_entries () const;
	/* id -> the engine build (ARDOUR::revision) that added the entry; empty for manual entries and
	 * for entries written before entries were stamped */
	std::map<std::string, std::string> blocklist_versions () const;
	/* plug-ins the engine died while loading without a crash signal (killed, power loss): id -> count.
	 * One is forgiven; a second in a row blocklists it. A clean load clears it. */
	std::map<std::string, int>         load_suspects () const;
	/* the build that stamps automatic entries; an automatic entry from another build is dropped on start */
	static std::string                 engine_build ();
	void begin_plugin_load_marker (std::string const& id);
	void end_plugin_load_marker ();
	/* async-signal-safe, for the host's signal handlers: mark the current load as a real crash (fatal
	 * signal), or drop the marker because the process is being ended on purpose (SIGTERM, watchdog) */
	static void load_marker_note_crash (int sig) noexcept;
	static void load_marker_discard () noexcept;
	/* Every host that loads plug-ins (the HypnoDAW app, hypnomix-engine) calls this once at start-up: a
	 * fatal signal (SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE) then marks a plug-in load in progress as a
	 * confirmed crash, and hands the signal on to the handler that was there before (or the default
	 * action). Without it a crash looks like a kill from outside and is forgiven once. POSIX only. */
	static void install_crash_marker_handlers () noexcept;

	/* RT-safe watchdog hooks (lock-free, no allocations) */
	int64_t            watchdog_limit_us () const { return _watchdog_limit_us; }
	uint32_t           watchdog_strikes_needed () const { return _watchdog_strikes_needed; }
	int64_t            watchdog_test_sleep_ms () const { return _watchdog_test_sleep_ms; }
	std::string const& watchdog_test_plugin () const { return _watchdog_test_plugin; }
	/* returns an in-flight slot (>= 0) or -1 when the table is full; pass it to rt_watchdog_exit */
	int                rt_watchdog_enter (const char* id, const char* name, int64_t now_us) noexcept;
	void               rt_watchdog_exit (int slot) noexcept;
	void               record_watchdog_bypass_rt (const char* id, const char* name, int64_t elapsed_ms, std::weak_ptr<PluginInsert> insert) noexcept;
	/* Whole-process stalls (swap, a starved machine, SIGSTOP) stop every thread at once, so they are not a
	 * plug-in's time. The watchdog monitor wakes every kMonitorPeriodUs; the time it woke up late is added
	 * here. Take rt_stall_total_us () when a call starts and pass it to rt_call_stall_us () when it ends: it
	 * returns how much of the call (at most elapsed_us) the process spent stalled, counting a stall the
	 * monitor has not woken up from yet. RT-safe (atomics only). */
	int64_t            rt_stall_total_us () const noexcept { return _stall_total_us.load (std::memory_order_acquire); }
	int64_t            rt_call_stall_us (int64_t stall_total_at_enter_us, int64_t now_us, int64_t elapsed_us) const noexcept;
	static constexpr int64_t kMonitorPeriodUs = 50 * 1000;

	void                             record_watchdog_bypass (std::string const& id, std::string const& name, int64_t elapsed_ms, std::string const& reason);
	std::vector<WatchdogBypassEntry> watchdog_bypassed ();
	void                             clear_watchdog_bypassed ();
	void                             clear_watchdog_bypassed_for (std::string const& id);

	void cancel_scan_all ();
	void cancel_scan_one ();
	void cancel_scan_timeout_all ();
	void cancel_scan_timeout_one ();
	void enable_scan_timeout ();

	void clear_vst_cache ();
	void clear_vst_blacklist ();
	void clear_au_cache ();
	void clear_au_blacklist ();
	void clear_vst3_cache ();
	void clear_vst3_blacklist ();

	const std::string get_default_windows_vst_path() const { return windows_vst_path; }
	const std::string get_default_lxvst_path() const { return lxvst_path; }

	static uint32_t cache_version ();
	bool cache_valid () const;

	void scan_log (std::vector<std::shared_ptr<PluginScanLogEntry> >&) const;
	void clear_stale_log ();

	bool whitelist (ARDOUR::PluginType, std::string const&, bool force);
	void blacklist (ARDOUR::PluginType, std::string const&);
	static std::string cache_file (ARDOUR::PluginType, std::string const&);

	bool rescan_plugin (ARDOUR::PluginType, std::string const&, size_t num = 0, size_t den = 1);
	void rescan_faulty ();

	/* always return LXVST for any VST subtype */
	static PluginType to_generic_vst (const PluginType);

	/* format plugin type to human readable name
	 * @param short use at most 4 chars (useful for ctrl-surface displays)
	 */
	static std::string plugin_type_name (const PluginType, bool short_name = true);

	bool cancelled () const { return _cancel_scan_all || _cancel_scan_one; }

	void reset_stats ();
	void stats_use_plugin (PluginInfoPtr const&);
	bool stats (PluginInfoPtr const&, int64_t& lru, uint64_t& use_count) const;
	void save_stats ();

	enum PluginStatusType {
		Normal = 0,
		Favorite,
		Hidden,
		Concealed
	};

	std::string user_plugin_metadata_dir () const;
	void save_statuses ();
	void set_status (ARDOUR::PluginType type, std::string const& unique_id, PluginStatusType status);
	PluginStatusType get_status (const PluginInfoPtr&) const;

	void save_tags ();

	std::string dump_untagged_plugins ();

	bool load_plugin_order_file (XMLNode &n) const;  //returns TRUE if the passed-in node has valid info
	void save_plugin_order_file (XMLNode &elem) const;

	enum TagType {
		FromPlug,           //tag info is being set from plugin metadata
		FromFactoryFile,    // ... from the factory metadata file
		FromUserFile,       // ... from the user's config data
		FromGui             // ... from the UI, in realtime: will emit a signal so ui can show "sanitized" string as it is generated
	};
	void set_tags (ARDOUR::PluginType type, std::string unique_id, std::string tags, std::string name, TagType tagtype);
	void reset_tags (PluginInfoPtr const&);
	std::string get_tags_as_string (PluginInfoPtr const&) const;
	std::vector<std::string> get_tags (PluginInfoPtr const&) const;

	enum TagFilter {
		All,
		OnlyFavorites,
		NoHidden
	};
	std::vector<std::string> get_all_tags (enum TagFilter) const;

	/** plugins were added to or removed from one of the PluginInfoLists
	 * This implies PluginScanLogChanged.
	 */
	PBD::Signal<void()> PluginListChanged;

	/** Plugin Statistics (use-count, recently-used) changed */
	PBD::Signal<void()> PluginStatsChanged;

	/** Plugin ScanLog changed */
	PBD::Signal<void()> PluginScanLogChanged;

	/** A single plugin's Hidden/Favorite status changed */
	PBD::Signal<void(ARDOUR::PluginType, std::string, PluginStatusType)> PluginStatusChanged; //PluginType t, string id, string tag

	/** A single plugin's Tags status changed */
	PBD::Signal<void(ARDOUR::PluginType, std::string, std::string)> PluginTagChanged; //PluginType t, string id, string tag

private:
	typedef std::shared_ptr<PluginScanLogEntry> PSLEPtr;

	struct PSLEPtrSort {
		bool operator() (PSLEPtr const& a, PSLEPtr const& b) const {
			return *a < *b;
		}
	};

	typedef std::set<PSLEPtr, PSLEPtrSort> PluginScanLog;
	PluginScanLog _plugin_scan_log;

	PSLEPtr scan_log_entry (PluginType const type, std::string const& path) {
		PSLEPtr psl = PSLEPtr (new PluginScanLogEntry (type, path));
		PluginScanLog::iterator i = _plugin_scan_log.find (psl);
		if (i == _plugin_scan_log.end ()) {
			_plugin_scan_log.insert (psl);
			i = _plugin_scan_log.find (psl);
		}
		return *i;
	}

	struct PluginTag {
		PluginType const  type;
		std::string const unique_id;
		std::string const name;
		std::string       tags;
		TagType           tagtype;

		PluginTag (ARDOUR::PluginType t, std::string const& id, std::string const& tag, std::string const& n, TagType tt)
			: type (t), unique_id (id), name(n), tags (tag), tagtype (tt) {}

		bool operator== (PluginTag const& other) const {
			return other.type == type && other.unique_id == unique_id;
		}

		bool operator< (PluginTag const& other) const {
			if (other.type == type) {
				return other.unique_id < unique_id;
			}
			return other.type < type;
		}
	};

	struct PluginStatus {
		PluginType const       type;
		std::string const      unique_id;
		PluginStatusType const status;

		PluginStatus (ARDOUR::PluginType t, std::string const& id, PluginStatusType s = Normal)
			: type (t), unique_id (id), status (s) {}

		bool operator==(const PluginStatus& other) const {
			return other.type == type && other.unique_id == unique_id;
		}

		bool operator<(const PluginStatus& other) const {
			if (other.type == type) {
				return other.unique_id < unique_id;
			}
			return other.type < type;
		}
	};

	struct PluginStats {
		PluginType const  type;
		std::string const unique_id;
		int64_t           lru;
		uint64_t          use_count;

		PluginStats (ARDOUR::PluginType t, std::string const& id, int64_t lru = 0, uint64_t use_count = 0)
			: type (t), unique_id (id), lru (lru), use_count (use_count) {}

		bool operator==(const PluginStats& other) const {
			return other.type == type && other.unique_id == unique_id;
		}

		bool operator<(const PluginStats& other) const {
			if (other.type == type) {
				return other.unique_id < unique_id;
			}
			return other.type < type;
		}
	};

	typedef std::set<PluginTag> PluginTagList;
	PluginTagList ptags;
	PluginTagList ftags; /* factory-file defaults */

	typedef std::set<PluginStatus> PluginStatusList;
	PluginStatusList statuses;

	typedef std::set<PluginStats> PluginStatsList;
	PluginStatsList statistics;

	ARDOUR::PluginInfoList  _empty_plugin_info;
	ARDOUR::PluginInfoList* _windows_vst_plugin_info;
	ARDOUR::PluginInfoList* _lxvst_plugin_info;
	ARDOUR::PluginInfoList* _mac_vst_plugin_info;
	ARDOUR::PluginInfoList* _vst3_plugin_info;
	ARDOUR::PluginInfoList* _ladspa_plugin_info;
	ARDOUR::PluginInfoList* _lv2_plugin_info;
	ARDOUR::PluginInfoList* _au_plugin_info;
	ARDOUR::PluginInfoList* _lua_plugin_info;

	std::map<uint32_t, std::string> rdf_type;

	std::string windows_vst_path;
	std::string lxvst_path;

	bool _cancel_scan_one;
	bool _cancel_scan_all;
	bool _cancel_scan_timeout_one;
	bool _cancel_scan_timeout_all;
	bool _enable_scan_timeout;

	void reset_scan_cancel_state (bool single = false);

	void get_all_plugins (PluginInfoList&) const;

	bool no_timeout () const { return _cancel_scan_timeout_one || _cancel_scan_timeout_all; }

	void detect_name_ambiguities (ARDOUR::PluginInfoList*);
	void detect_type_ambiguities (ARDOUR::PluginInfoList&);

	void detect_ambiguities ();

	void conceal_duplicates (ARDOUR::PluginInfoList*, ARDOUR::PluginInfoList*);

	void load_statuses ();
	void load_tags ();
	void load_stats ();

	void load_scanlog ();
	void save_scanlog ();

	std::string sanitize_tag (const std::string) const;

	void ladspa_refresh ();
	void lua_refresh ();
	void lua_refresh_cb ();
	void windows_vst_refresh (bool cache_only);
	void mac_vst_refresh (bool cache_only);
	void lxvst_refresh (bool cache_only);
	void vst3_refresh (bool cache_only);

	void add_lrdf_data (PBD::Searchpath const&);
	void add_lrdf_presets (std::string domain);

#ifdef AUDIOUNIT_SUPPORT
	void au_refresh (bool cache_only = false);
	void auv2_plugin (CAComponentDescription const&, AUv2Info const&);
	int  auv2_discover (AUv2DescStr const&, bool);
	bool run_auv2_scanner_app (CAComponentDescription const&, AUv2DescStr const&, PSLEPtr) const;
#endif

	void lv2_plugin (std::string const&, PluginScanLogEntry::PluginScanResult, std::string const&, bool);
	void lv2_refresh ();

	int windows_vst_discover_from_path (std::string path, bool cache_only = false);
	int mac_vst_discover_from_path (std::string path, std::set<std::string>&, bool cache_only = false);
	int lxvst_discover_from_path (std::string path, bool cache_only = false);
#if (defined WINDOWS_VST_SUPPORT || defined MACVST_SUPPORT || defined LXVST_SUPPORT)
	bool vst2_plugin (std::string const& module_path, ARDOUR::PluginType, VST2Info const&);
	bool run_vst2_scanner_app (std::string bundle_path, PSLEPtr) const;
	int vst2_discover (std::string path, ARDOUR::PluginType, bool cache_only = false);
#endif

	int vst3_discover_from_path (std::string const& path, bool cache_only = false);
	int vst3_discover (std::string const& path, bool cache_only = false);
#ifdef VST3_SUPPORT
	void vst3_plugin (std::string const&, std::string const&, VST3Info const&);
	bool run_vst3_scanner_app (std::string bundle_path, PSLEPtr) const;
#endif

	int ladspa_discover (std::string path);

	std::string get_ladspa_category (uint32_t id);
	std::vector<uint32_t> ladspa_plugin_whitelist;

	PBD::ScopedConnection lua_refresh_connection;
	PBD::Mutex _lock;

	void load_blocklist ();
	void save_blocklist_locked () const;
	void save_suspects_locked () const;
	std::string suspects_file_path () const;
	void write_load_marker_locked () const;
	std::string blocklist_file_path () const;
	void load_watchdog_bypassed_locked ();
	void save_watchdog_bypassed_locked () const;
	std::string watchdog_bypassed_file_path () const;
	std::string loading_marker_path () const;
	void init_watchdog ();
	void shutdown_watchdog ();
	void watchdog_monitor_loop ();
	void drain_watchdog_slots ();

	struct WatchdogBypassSlot {
		std::atomic<uint32_t>       state { 0 }; /* 0=free, 1=writing, 2=ready, 3=draining */
		char                        id[256];
		char                        name[128];
		int64_t                     elapsed_ms { 0 };
		std::weak_ptr<PluginInsert> insert;
	};
	static constexpr size_t kWatchdogSlots = 16;

	mutable std::mutex                 _isolation_lock;
	std::map<std::string, std::string> _blocklist;
	std::map<std::string, std::string> _blocklist_version;
	std::map<std::string, std::pair<int, std::string> > _load_suspects; /* id -> (count, engine build) */
	/* loads in progress, oldest first, with the thread that runs each (loads nest, and the MCP thread can
	 * load while the main thread does); the marker names the newest */
	std::vector<std::pair<std::thread::id, std::string> > _loading_ids;
	std::vector<WatchdogBypassEntry>   _watchdog_bypassed;

	int64_t               _watchdog_limit_us { 500 * 1000 };
	int64_t               _watchdog_hang_limit_us { 3000 * 1000 };
	uint32_t              _watchdog_strikes_needed { 2 };
	int64_t               _watchdog_test_sleep_ms { 0 };
	int64_t               _load_test_sleep_ms { 0 }; /* tests: hold every plug-in load this long, marker written */
	std::string           _watchdog_test_plugin;
	/* One in-flight slot per concurrent process call (the engine runs routes on several
	 * threads), so a hang is attributed to the right plug-in. */
	struct RTInFlight {
		std::atomic<uint32_t> busy { 0 };     /* 0=free, 1=claimed */
		std::atomic<int64_t>  enter_us { 0 }; /* 0 while filling or idle; published last */
		char                  id[256];
		char                  name[128];
	};
	static constexpr size_t kInFlightSlots = 64;
	RTInFlight            _rt_inflight[kInFlightSlots];
	WatchdogBypassSlot    _watchdog_slots[kWatchdogSlots];
	std::mutex            _monitor_mutex;
	std::condition_variable _monitor_cv;
	std::atomic<int64_t>  _stall_total_us { 0 };    /* sum of the monitor's late wake-ups (process stalls) */
	std::atomic<int64_t>  _monitor_alive_us { 0 };  /* when the monitor last ran (0: not started) */
	bool                  _monitor_stop { false };
	std::thread           _monitor_thread;

	static PluginManager* _instance; // singleton
	PluginManager ();
};

} /* namespace ARDOUR */


