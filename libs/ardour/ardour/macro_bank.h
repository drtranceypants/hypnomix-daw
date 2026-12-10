/*
 * Copyright (C) 2026 HypnoMix Studio
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "pbd/command.h"
#include "pbd/id.h"
#include "pbd/rcu.h"
#include "pbd/signals.h"
#include "pbd/xml++.h"

#include "ardour/automation_control.h"
#include "ardour/libardour_visibility.h"
#include "ardour/processor.h"
#include "ardour/types.h"

namespace ARDOUR {

class PluginInsert;
class Route;
class Session;

class LIBARDOUR_API MacroControl : public AutomationControl
{
public:
	enum CurveType {
		Linear = 0,
		Log    = 1,
		Exp    = 2
	};

	struct Target {
		std::string                        id;
		PBD::ID                            processor_id;
		uint32_t                           control_id;
		std::string                        lv2_symbol;
		double                             min_val;
		double                             max_val;
		CurveType                          curve;
		AutoState                          prev_auto_state;
		std::weak_ptr<PluginInsert>        plugin_insert;
		std::weak_ptr<AutomationControl>   control;

		Target ()
			: control_id (0)
			, min_val (0.0)
			, max_val (1.0)
			, curve (Linear)
			, prev_auto_state (Off)
		{}
	};

	typedef std::vector<Target> TargetList;

	MacroControl (Session& s, uint32_t index, std::shared_ptr<AutomationList> list = std::shared_ptr<AutomationList> ());
	~MacroControl ();

	uint32_t macro_index () const { return _index; }

	std::string macro_name () const;
	void        set_macro_name (const std::string& name);

	/** Compute the mapped target parameter value for a normalized macro value x in [0, 1]. */
	static double map_value (double x, const Target& t);

	static std::string curve_to_string (CurveType c);
	static bool        string_to_curve (const std::string& s, CurveType& out);

	/** Thread-safe snapshot of current targets. */
	TargetList targets () const;

	/** Add or replace a mapping. Returns the assigned mapping id. */
	std::string add_target (Target t, bool replace_existing = false);

	/** Remove a mapping by id. Restores target's previous automation state if still alive. */
	bool remove_target (const std::string& mapping_id);

	/** Remove all mappings targeting a given processor id (e.g. when a plug-in is deleted). */
	void prune_processor (const PBD::ID& processor_id);

	/** Replace the full target list (used by load / undo). */
	void set_targets (const TargetList& list);

	/** Push the current macro value to all resolved targets (UI thread). */
	void apply_to_targets ();

	/** Resolve weak pointers for all targets against the session's routes. */
	void resolve_targets ();

	/** RT-safe automation playback: evaluates AutomationList and pushes directly to plug-ins. */
	void automation_run (samplepos_t start, pframes_t nframes) override;

	/** RT-safe scalar update from modulators (pushes directly to mapped targets without signals/allocs). */
	void set_value_rt (double val, samplepos_t when) override;

protected:
	void actually_set_value (double val, PBD::Controllable::GroupControlDisposition gcd) override;

private:
	void connect_drop_signals (const TargetList& list);

	uint32_t                            _index;
	mutable std::mutex                  _name_mutex;
	std::string                         _macro_name;
	SerializedRCUManager<TargetList>    _targets;
	PBD::ScopedConnectionList           _drop_connections;
	uint32_t                            _next_mapping_seq;
};

class LIBARDOUR_API MacroBankProcessor : public Processor
{
public:
	static const uint32_t NUM_MACROS = 16;

	struct Variation {
		std::string         id;
		std::string         name;
		std::vector<double> values; /* length NUM_MACROS */
	};

	MacroBankProcessor (Session& s);
	~MacroBankProcessor ();

	bool can_support_io_configuration (const ChanCount& in, ChanCount& out) override;
	bool configure_io (ChanCount in, ChanCount out) override;

	void run (BufferSet& bufs, samplepos_t start_sample, samplepos_t end_sample, double speed, pframes_t nframes, bool result_required) override;

	std::shared_ptr<MacroControl> macro (uint32_t index) const;

	/** Resolve all unresolved macro targets across all 16 macros. */
	void resolve_targets ();

	/** Macro Variations (Live 12 style snapshots of macro values, persisted in XML). */
	std::vector<Variation> variations () const;
	Variation              save_variation (const std::string& name, const std::string& existing_id = "");
	bool                   recall_variation (const std::string& id_or_name, Variation* recalled_out = nullptr);
	bool                   delete_variation (const std::string& id_or_name);
	void                   set_variations (const std::vector<Variation>& list);

	/** Snapshot and restore macro names, values, mappings, and variations for undo/redo. */
	XMLNode* snapshot_state () const;
	void     restore_snapshot (const XMLNode& node);

	int set_state (const XMLNode& node, int version) override;

	/** Find an existing MacroBankProcessor on route r, or null if none. */
	static std::shared_ptr<MacroBankProcessor> find_on_route (std::shared_ptr<Route> const& r);

	/** Find or create-and-insert a MacroBankProcessor on route r (before plug-ins). */
	static std::shared_ptr<MacroBankProcessor> ensure_on_route (Session& s, std::shared_ptr<Route> const& r);

	/** Resolve targets on every MacroBankProcessor in the session (called after session load). */
	static void resolve_all (Session& s);

protected:
	XMLNode& state () const override;

private:
	std::vector<std::shared_ptr<MacroControl>> _macros;
	mutable std::mutex                         _variations_mutex;
	std::vector<Variation>                     _variations;
	uint32_t                                   _next_variation_seq;
};

class LIBARDOUR_API MacroBankCommand : public PBD::Command
{
public:
	MacroBankCommand (std::shared_ptr<MacroBankProcessor> bank, const std::string& name, const XMLNode& before, const XMLNode& after);
	~MacroBankCommand ();

	void operator() () override;
	void undo () override;

	XMLNode& get_state () const override;

	/** A target value (and automation state) to put back on undo, e.g. the value a new mapping overwrote. */
	void add_undo_value (std::shared_ptr<AutomationControl> const& c, double value, AutoState state);

private:
	struct UndoValue {
		std::weak_ptr<AutomationControl> control;
		double                           value;
		AutoState                        state;
	};

	std::weak_ptr<MacroBankProcessor> _bank;
	XMLNode                           _before;
	XMLNode                           _after;
	std::vector<UndoValue>            _undo_values;
};

} // namespace ARDOUR
