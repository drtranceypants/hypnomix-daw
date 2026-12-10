/*
 * Copyright (C) 2026 HypnoMix Studio
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <sstream>

#include "pbd/compose.h"
#include "pbd/i18n.h"

#include "ardour/automation_list.h"
#include "ardour/lv2_plugin.h"
#include "ardour/macro_bank.h"
#include "ardour/parameter_descriptor.h"
#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"
#include "ardour/route.h"
#include "ardour/session.h"

using namespace ARDOUR;

const uint32_t MacroBankProcessor::NUM_MACROS;

namespace {

static ParameterDescriptor
make_macro_descriptor (uint32_t index)
{
	Evoral::Parameter param (MacroAutomation, 0, index);
	ParameterDescriptor desc (param);
	desc.lower  = 0.0f;
	desc.upper  = 1.0f;
	desc.normal = 0.0f;
	desc.label  = string_compose ("Macro %1", index + 1);
	return desc;
}

static std::shared_ptr<PluginInsert>
find_plugin_insert_by_id (Session& session, const PBD::ID& proc_id)
{
	std::shared_ptr<RouteList const> routes = session.get_routes ();
	if (!routes) {
		return std::shared_ptr<PluginInsert> ();
	}
	for (auto const& r : *routes) {
		if (!r) {
			continue;
		}
		for (uint32_t n = 0;; ++n) {
			std::shared_ptr<Processor> proc = r->nth_plugin (n);
			if (!proc) {
				break;
			}
			if (proc->id () == proc_id) {
				return std::dynamic_pointer_cast<PluginInsert> (proc);
			}
		}
	}
	return std::shared_ptr<PluginInsert> ();
}

static uint32_t
resolve_control_id (std::shared_ptr<PluginInsert> const& pi, const std::string& lv2_symbol, uint32_t fallback_id)
{
	if (!pi || !pi->plugin ()) {
		return fallback_id;
	}
#ifdef LV2_SUPPORT
	if (!lv2_symbol.empty ()) {
		std::shared_ptr<LV2Plugin> lv2 = std::dynamic_pointer_cast<LV2Plugin> (pi->plugin (0));
		if (lv2) {
			std::shared_ptr<Plugin> pip = pi->plugin (0);
			for (uint32_t ppi = 0; ppi < pip->parameter_count (); ++ppi) {
				bool ok = false;
				uint32_t cid = pip->nth_parameter (ppi, ok);
				if (ok && lv2->port_symbol (cid) == lv2_symbol) {
					return cid;
				}
			}
		}
	}
#endif
	return fallback_id;
}

} // anonymous namespace

/* ---- MacroControl ---- */

MacroControl::MacroControl (Session& s, uint32_t index, std::shared_ptr<AutomationList> list)
	: AutomationControl (s,
	                     Evoral::Parameter (MacroAutomation, 0, index),
	                     make_macro_descriptor (index),
	                     list ? list : std::shared_ptr<AutomationList> (new AutomationList (Evoral::Parameter (MacroAutomation, 0, index), s)),
	                     string_compose ("Macro %1", index + 1))
	, _index (index)
	, _macro_name (string_compose ("Macro %1", index + 1))
	, _targets (new TargetList ())
	, _next_mapping_seq (1)
{
}

MacroControl::~MacroControl ()
{
	_drop_connections.drop_connections ();
}

std::string
MacroControl::macro_name () const
{
	std::lock_guard<std::mutex> lk (_name_mutex);
	return _macro_name;
}

void
MacroControl::set_macro_name (const std::string& name)
{
	std::lock_guard<std::mutex> lk (_name_mutex);
	_macro_name = name;
}

std::string
MacroControl::curve_to_string (CurveType c)
{
	switch (c) {
		case Log:
			return "log";
		case Exp:
			return "exp";
		case Linear:
		default:
			return "linear";
	}
}

bool
MacroControl::string_to_curve (const std::string& s, CurveType& out)
{
	if (s == "linear") {
		out = Linear;
		return true;
	}
	if (s == "log") {
		out = Log;
		return true;
	}
	if (s == "exp") {
		out = Exp;
		return true;
	}
	return false;
}

double
MacroControl::map_value (double x, const Target& t)
{
	x = std::min (1.0, std::max (0.0, x));
	double val = 0.0;
	switch (t.curve) {
		case Log:
			if (t.min_val > 0.0 && t.max_val > 0.0) {
				val = t.min_val * std::pow (t.max_val / t.min_val, x);
			} else {
				const double shaped = std::log1p (x * (M_E - 1.0));
				val                 = t.min_val + shaped * (t.max_val - t.min_val);
			}
			break;
		case Exp: {
			const double shaped = (std::exp (x) - 1.0) / (M_E - 1.0);
			val                 = t.min_val + shaped * (t.max_val - t.min_val);
			break;
		}
		case Linear:
		default:
			val = t.min_val + x * (t.max_val - t.min_val);
			break;
	}
	if (std::shared_ptr<AutomationControl> ctrl = t.control.lock ()) {
		const double lo = std::min ((double)ctrl->lower (), (double)ctrl->upper ());
		const double hi = std::max ((double)ctrl->lower (), (double)ctrl->upper ());
		val             = std::min (hi, std::max (lo, val));
	}
	return val;
}

MacroControl::TargetList
MacroControl::targets () const
{
	std::shared_ptr<TargetList const> r = _targets.reader ();
	return r ? *r : TargetList ();
}

void
MacroControl::connect_drop_signals (const TargetList& list)
{
	_drop_connections.drop_connections ();
	std::vector<PBD::ID> seen;
	for (auto const& t : list) {
		if (std::find (seen.begin (), seen.end (), t.processor_id) != seen.end ()) {
			continue;
		}
		if (std::shared_ptr<PluginInsert> pi = t.plugin_insert.lock ()) {
			seen.push_back (t.processor_id);
			const PBD::ID pid = t.processor_id;
			pi->DropReferences.connect_same_thread (_drop_connections, [this, pid] () {
				this->prune_processor (pid);
			});
		}
	}
}

std::string
MacroControl::add_target (Target t, bool replace_existing)
{
	if (t.id.empty ()) {
		t.id = string_compose ("m%1_%2", _index, _next_mapping_seq++);
	}
	if (std::shared_ptr<AutomationControl> ctrl = t.control.lock ()) {
		t.prev_auto_state = ctrl->automation_state ();
		if (t.prev_auto_state != Off) {
			ctrl->set_automation_state (Off);
		}
	}
	const std::string assigned_id = t.id;
	TargetList        copy_for_signals;
	{
		RCUWriter<TargetList>       writer (_targets);
		std::shared_ptr<TargetList> list = writer.get_copy ();

		if (replace_existing) {
			list->erase (
				std::remove_if (list->begin (), list->end (), [&] (const Target& existing) {
					return existing.processor_id == t.processor_id && existing.control_id == t.control_id;
				}),
				list->end ());
		}

		list->push_back (t);
		copy_for_signals = *list;
	}

	connect_drop_signals (copy_for_signals);
	apply_to_targets ();
	return assigned_id;
}

bool
MacroControl::remove_target (const std::string& mapping_id)
{
	AutoState                        restore_state = Off;
	std::shared_ptr<AutomationControl> restore_ctrl;
	bool                             found = false;

	TargetList copy_for_signals;
	{
		RCUWriter<TargetList> writer (_targets);
		std::shared_ptr<TargetList> list = writer.get_copy ();
		for (auto it = list->begin (); it != list->end (); ++it) {
			if (it->id == mapping_id) {
				restore_state = it->prev_auto_state;
				restore_ctrl  = it->control.lock ();
				list->erase (it);
				found = true;
				break;
			}
		}
		if (found) {
			copy_for_signals = *list;
		}
	}

	if (found) {
		if (restore_ctrl && restore_state != Off) {
			restore_ctrl->set_automation_state (restore_state);
		}
		connect_drop_signals (copy_for_signals);
	}
	return found;
}

void
MacroControl::prune_processor (const PBD::ID& processor_id)
{
	TargetList copy_for_signals;
	bool       changed = false;
	{
		RCUWriter<TargetList> writer (_targets);
		std::shared_ptr<TargetList> list = writer.get_copy ();
		const size_t before = list->size ();
		list->erase (
			std::remove_if (list->begin (), list->end (), [&] (const Target& t) {
				return t.processor_id == processor_id;
			}),
			list->end ());
		changed = (list->size () != before);
		if (changed) {
			copy_for_signals = *list;
		}
	}
	if (changed) {
		connect_drop_signals (copy_for_signals);
	}
}

void
MacroControl::set_targets (const TargetList& new_list)
{
	{
		RCUWriter<TargetList>       writer (_targets);
		std::shared_ptr<TargetList> list = writer.get_copy ();
		*list = new_list;
	}
	connect_drop_signals (new_list);
}

void
MacroControl::apply_to_targets ()
{
	const double val = std::min (1.0, std::max (0.0, get_value ()));
	std::shared_ptr<TargetList const> r = _targets.reader ();
	if (!r) {
		return;
	}
	for (auto const& t : *r) {
		if (std::shared_ptr<AutomationControl> ctrl = t.control.lock ()) {
			const double mapped = map_value (val, t);
			ctrl->set_value (mapped, PBD::Controllable::NoGroup);
		}
	}
}

void
MacroControl::resolve_targets ()
{
	TargetList copy_for_signals;
	{
		RCUWriter<TargetList> writer (_targets);
		std::shared_ptr<TargetList> list = writer.get_copy ();
		for (auto& t : *list) {
			std::shared_ptr<PluginInsert> pi = find_plugin_insert_by_id (_session, t.processor_id);
			if (!pi) {
				t.plugin_insert.reset ();
				t.control.reset ();
				continue;
			}
			t.control_id    = resolve_control_id (pi, t.lv2_symbol, t.control_id);
			t.plugin_insert = pi;
			Evoral::Parameter param (PluginAutomation, 0, t.control_id);
			std::shared_ptr<AutomationControl> ctrl = pi->automation_control (param);
			t.control = ctrl;
			if (ctrl && ctrl->automation_state () != Off) {
				ctrl->set_automation_state (Off);
			}
		}
		copy_for_signals = *list;
	}
	connect_drop_signals (copy_for_signals);
}

void
MacroControl::actually_set_value (double val, PBD::Controllable::GroupControlDisposition gcd)
{
	val = std::min (1.0, std::max (0.0, val));
	AutomationControl::actually_set_value (val, gcd);
	apply_to_targets ();
}

void
MacroControl::set_value_rt (double val, samplepos_t when)
{
	val = std::min (1.0, std::max (0.0, val));
	Control::set_double (val, timepos_t (when), false);

	std::shared_ptr<TargetList const> r = _targets.reader ();
	if (!r) {
		return;
	}
	for (auto const& t : *r) {
		std::shared_ptr<AutomationControl> ctrl = t.control.lock ();
		if (!ctrl) {
			continue;
		}
		const double mapped = map_value (val, t);
		if (std::shared_ptr<PlugInsertBase::PluginControl> pc = std::dynamic_pointer_cast<PlugInsertBase::PluginControl> (ctrl)) {
			pc->set_parameter_rt (mapped);
		} else {
			ctrl->set_value_rt (mapped, when);
		}
	}
}

void
MacroControl::automation_run (samplepos_t start, pframes_t /*nframes*/)
{
	if (!automation_playback ()) {
		return;
	}
	if (!_list) {
		return;
	}
	bool   valid = false;
	double val   = _list->rt_safe_eval (timepos_t (start), valid);
	if (!valid) {
		return;
	}
	set_value_rt (val, start);
}

/* ---- MacroBankProcessor ---- */

MacroBankProcessor::MacroBankProcessor (Session& s)
	: Processor (s, X_("Macro Bank"), Temporal::TimeDomainProvider (Temporal::AudioTime))
	, _next_variation_seq (1)
{
	_macros.reserve (NUM_MACROS);
	for (uint32_t i = 0; i < NUM_MACROS; ++i) {
		std::shared_ptr<MacroControl> mc (new MacroControl (s, i));
		_macros.push_back (mc);
		add_control (mc);
	}
}

MacroBankProcessor::~MacroBankProcessor ()
{
}

bool
MacroBankProcessor::can_support_io_configuration (const ChanCount& in, ChanCount& out)
{
	out = in;
	return true;
}

bool
MacroBankProcessor::configure_io (ChanCount in, ChanCount out)
{
	return Processor::configure_io (in, out);
}

void
MacroBankProcessor::run (BufferSet& /*bufs*/, samplepos_t start_sample, samplepos_t /*end_sample*/, double /*speed*/, pframes_t nframes, bool /*result_required*/)
{
	if (!active ()) {
		return;
	}
	automation_run (start_sample, nframes);
}

std::shared_ptr<MacroControl>
MacroBankProcessor::macro (uint32_t index) const
{
	if (index >= _macros.size ()) {
		return std::shared_ptr<MacroControl> ();
	}
	return _macros[index];
}

void
MacroBankProcessor::resolve_targets ()
{
	for (auto const& mc : _macros) {
		if (mc) {
			mc->resolve_targets ();
		}
	}
}

std::vector<MacroBankProcessor::Variation>
MacroBankProcessor::variations () const
{
	std::lock_guard<std::mutex> lk (_variations_mutex);
	return _variations;
}

MacroBankProcessor::Variation
MacroBankProcessor::save_variation (const std::string& name, const std::string& existing_id)
{
	std::vector<double> vals (NUM_MACROS, 0.0);
	for (uint32_t i = 0; i < _macros.size () && i < NUM_MACROS; ++i) {
		vals[i] = _macros[i] ? _macros[i]->get_value () : 0.0;
	}

	std::lock_guard<std::mutex> lk (_variations_mutex);
	if (!existing_id.empty ()) {
		for (auto& v : _variations) {
			if (v.id == existing_id) {
				if (!name.empty ()) {
					v.name = name;
				}
				v.values = vals;
				_session.set_dirty ();
				return v;
			}
		}
	}
	Variation v;
	v.id     = string_compose ("var_%1", _next_variation_seq++);
	v.name   = name.empty () ? string_compose ("Variation %1", _variations.size () + 1) : name;
	v.values = vals;
	_variations.push_back (v);
	_session.set_dirty ();
	return v;
}

bool
MacroBankProcessor::recall_variation (const std::string& id_or_name, Variation* recalled_out)
{
	Variation found;
	bool      ok = false;
	{
		std::lock_guard<std::mutex> lk (_variations_mutex);
		for (auto const& v : _variations) {
			if (v.id == id_or_name || v.name == id_or_name) {
				found = v;
				ok    = true;
				break;
			}
		}
	}
	if (!ok) {
		return false;
	}
	for (uint32_t i = 0; i < _macros.size () && i < found.values.size (); ++i) {
		if (_macros[i]) {
			_macros[i]->set_value (std::min (1.0, std::max (0.0, found.values[i])), PBD::Controllable::NoGroup);
		}
	}
	if (recalled_out) {
		*recalled_out = found;
	}
	_session.set_dirty ();
	return true;
}

bool
MacroBankProcessor::delete_variation (const std::string& id_or_name)
{
	std::lock_guard<std::mutex> lk (_variations_mutex);
	for (auto it = _variations.begin (); it != _variations.end (); ++it) {
		if (it->id == id_or_name || it->name == id_or_name) {
			_variations.erase (it);
			_session.set_dirty ();
			return true;
		}
	}
	return false;
}

void
MacroBankProcessor::set_variations (const std::vector<Variation>& list)
{
	std::lock_guard<std::mutex> lk (_variations_mutex);
	_variations = list;
}

XMLNode*
MacroBankProcessor::snapshot_state () const
{
	XMLNode* root = new XMLNode (X_("MacroBankSnapshot"));
	for (uint32_t i = 0; i < _macros.size (); ++i) {
		const std::shared_ptr<MacroControl>& mc = _macros[i];
		XMLNode* mnode = new XMLNode (X_("Macro"));
		mnode->set_property (X_("index"), i);
		mnode->set_property (X_("name"), mc->macro_name ());
		mnode->set_property (X_("value"), mc->get_value ());
		for (auto const& t : mc->targets ()) {
			XMLNode* tnode = new XMLNode (X_("Target"));
			tnode->set_property (X_("id"), t.id);
			tnode->set_property (X_("processor-id"), t.processor_id.to_s ());
			tnode->set_property (X_("control-id"), t.control_id);
			if (!t.lv2_symbol.empty ()) {
				tnode->set_property (X_("symbol"), t.lv2_symbol);
			}
			tnode->set_property (X_("min"), t.min_val);
			tnode->set_property (X_("max"), t.max_val);
			tnode->set_property (X_("curve"), MacroControl::curve_to_string (t.curve));
			tnode->set_property (X_("prev-auto-state"), auto_state_to_string (t.prev_auto_state));
			mnode->add_child_nocopy (*tnode);
		}
		root->add_child_nocopy (*mnode);
	}
	{
		std::lock_guard<std::mutex> lk (_variations_mutex);
		if (!_variations.empty ()) {
			XMLNode* vroot = new XMLNode (X_("Variations"));
			for (auto const& v : _variations) {
				XMLNode* vn = new XMLNode (X_("Variation"));
				vn->set_property (X_("id"), v.id);
				vn->set_property (X_("name"), v.name);
				std::ostringstream vs;
				vs.imbue (std::locale::classic ());
				vs.precision (12);
				for (size_t k = 0; k < v.values.size (); ++k) {
					if (k > 0) {
						vs << ",";
					}
					vs << v.values[k];
				}
				vn->set_property (X_("values"), vs.str ());
				vroot->add_child_nocopy (*vn);
			}
			root->add_child_nocopy (*vroot);
		}
	}
	return root;
}

static std::vector<MacroBankProcessor::Variation>
parse_variations_xml (const XMLNode& node, uint32_t& seq_out)
{
	std::vector<MacroBankProcessor::Variation> out;
	for (auto const* child : node.children ()) {
		if (child->name () != X_("Variations")) {
			continue;
		}
		for (auto const* vn : child->children ()) {
			if (vn->name () != X_("Variation")) {
				continue;
			}
			MacroBankProcessor::Variation v;
			vn->get_property (X_("id"), v.id);
			vn->get_property (X_("name"), v.name);
			v.values.assign (MacroBankProcessor::NUM_MACROS, 0.0);
			std::string vals_str;
			if (vn->get_property (X_("values"), vals_str)) {
				std::istringstream is (vals_str);
				is.imbue (std::locale::classic ());
				std::string tok;
				size_t      idx = 0;
				while (std::getline (is, tok, ',') && idx < MacroBankProcessor::NUM_MACROS) {
					char*  end = nullptr;
					double d   = std::strtod (tok.c_str (), &end);
					if (end && *end == '\0' && std::isfinite (d)) {
						v.values[idx] = std::min (1.0, std::max (0.0, d));
					}
					++idx;
				}
			}
			if (v.id.empty ()) {
				v.id = string_compose ("var_%1", seq_out++);
			} else if (v.id.rfind ("var_", 0) == 0) {
				uint32_t n = (uint32_t)std::strtoul (v.id.c_str () + 4, nullptr, 10);
				if (n >= seq_out) {
					seq_out = n + 1;
				}
			}
			out.push_back (v);
		}
	}
	return out;
}

void
MacroBankProcessor::restore_snapshot (const XMLNode& node)
{
	for (auto const* child : node.children ()) {
		if (child->name () != X_("Macro")) {
			continue;
		}
		uint32_t idx = 0;
		if (!child->get_property (X_("index"), idx) || idx >= _macros.size ()) {
			continue;
		}
		std::shared_ptr<MacroControl> mc = _macros[idx];
		std::string name;
		if (child->get_property (X_("name"), name)) {
			mc->set_macro_name (name);
		}
		MacroControl::TargetList tlist;
		for (auto const* tnode : child->children ()) {
			if (tnode->name () != X_("Target")) {
				continue;
			}
			MacroControl::Target t;
			tnode->get_property (X_("id"), t.id);
			std::string pid_str;
			if (tnode->get_property (X_("processor-id"), pid_str)) {
				t.processor_id = PBD::ID (pid_str);
			}
			tnode->get_property (X_("control-id"), t.control_id);
			tnode->get_property (X_("symbol"), t.lv2_symbol);
			tnode->get_property (X_("min"), t.min_val);
			tnode->get_property (X_("max"), t.max_val);
			std::string curve_str;
			if (tnode->get_property (X_("curve"), curve_str)) {
				MacroControl::string_to_curve (curve_str, t.curve);
			}
			std::string auto_str;
			if (tnode->get_property (X_("prev-auto-state"), auto_str)) {
				t.prev_auto_state = string_to_auto_state (auto_str);
			}
			tlist.push_back (t);
		}
		mc->set_targets (tlist);
		mc->resolve_targets ();

		double val = 0.0;
		if (child->get_property (X_("value"), val)) {
			mc->set_value (val, PBD::Controllable::NoGroup);
		} else {
			mc->apply_to_targets ();
		}
	}
	{
		std::lock_guard<std::mutex> lk (_variations_mutex);
		_variations = parse_variations_xml (node, _next_variation_seq);
	}
	_session.set_dirty ();
}

XMLNode&
MacroBankProcessor::state () const
{
	XMLNode& node (Processor::state ());
	node.set_property (X_("type"), X_("macrobank"));

	XMLNode* snap = snapshot_state ();
	for (auto const* child : snap->children ()) {
		node.add_child_copy (*child);
	}
	delete snap;
	return node;
}

int
MacroBankProcessor::set_state (const XMLNode& node, int version)
{
	if (Processor::set_state (node, version)) {
		return -1;
	}
	for (auto const* child : node.children ()) {
		if (child->name () != X_("Macro")) {
			continue;
		}
		uint32_t idx = 0;
		if (!child->get_property (X_("index"), idx) || idx >= _macros.size ()) {
			continue;
		}
		std::shared_ptr<MacroControl> mc = _macros[idx];
		std::string name;
		if (child->get_property (X_("name"), name)) {
			mc->set_macro_name (name);
		}
		MacroControl::TargetList tlist;
		for (auto const* tnode : child->children ()) {
			if (tnode->name () != X_("Target")) {
				continue;
			}
			MacroControl::Target t;
			tnode->get_property (X_("id"), t.id);
			std::string pid_str;
			if (tnode->get_property (X_("processor-id"), pid_str)) {
				t.processor_id = PBD::ID (pid_str);
			}
			tnode->get_property (X_("control-id"), t.control_id);
			tnode->get_property (X_("symbol"), t.lv2_symbol);
			tnode->get_property (X_("min"), t.min_val);
			tnode->get_property (X_("max"), t.max_val);
			std::string curve_str;
			if (tnode->get_property (X_("curve"), curve_str)) {
				MacroControl::string_to_curve (curve_str, t.curve);
			}
			std::string auto_str;
			if (tnode->get_property (X_("prev-auto-state"), auto_str)) {
				t.prev_auto_state = string_to_auto_state (auto_str);
			}
			tlist.push_back (t);
		}
		mc->set_targets (tlist);
		double val = 0.0;
		if (child->get_property (X_("value"), val)) {
			mc->set_value (val, PBD::Controllable::NoGroup);
		}
	}
	{
		std::lock_guard<std::mutex> lk (_variations_mutex);
		_variations = parse_variations_xml (node, _next_variation_seq);
	}
	return 0;
}

std::shared_ptr<MacroBankProcessor>
MacroBankProcessor::find_on_route (std::shared_ptr<Route> const& r)
{
	std::shared_ptr<MacroBankProcessor> found;
	if (!r) {
		return found;
	}
	r->foreach_processor ([&found] (std::weak_ptr<Processor> wp) {
		if (found) {
			return;
		}
		if (std::shared_ptr<Processor> p = wp.lock ()) {
			if (std::shared_ptr<MacroBankProcessor> mb = std::dynamic_pointer_cast<MacroBankProcessor> (p)) {
				found = mb;
			}
		}
	});
	return found;
}

std::shared_ptr<MacroBankProcessor>
MacroBankProcessor::ensure_on_route (Session& s, std::shared_ptr<Route> const& r)
{
	if (!r) {
		return std::shared_ptr<MacroBankProcessor> ();
	}
	std::shared_ptr<MacroBankProcessor> existing = find_on_route (r);
	if (existing) {
		return existing;
	}
	std::shared_ptr<MacroBankProcessor> bank (new MacroBankProcessor (s));
	bank->activate ();
	std::shared_ptr<Processor> first_plugin = r->nth_plugin (0);
	int rc = 0;
	if (first_plugin) {
		rc = r->add_processor (bank, first_plugin, nullptr);
	} else {
		rc = r->add_processor (bank, PreFader, nullptr);
	}
	if (rc != 0) {
		return std::shared_ptr<MacroBankProcessor> ();
	}
	return bank;
}

void
MacroBankProcessor::resolve_all (Session& s)
{
	std::shared_ptr<RouteList const> routes = s.get_routes ();
	if (!routes) {
		return;
	}
	for (auto const& r : *routes) {
		if (!r) {
			continue;
		}
		if (std::shared_ptr<MacroBankProcessor> bank = find_on_route (r)) {
			bank->resolve_targets ();
		}
	}
}

/* ---- MacroBankCommand ---- */

MacroBankCommand::MacroBankCommand (std::shared_ptr<MacroBankProcessor> bank, const std::string& name, const XMLNode& before, const XMLNode& after)
	: PBD::Command (name)
	, _bank (bank)
	, _before (before)
	, _after (after)
{
}

MacroBankCommand::~MacroBankCommand ()
{
}

void
MacroBankCommand::operator() ()
{
	if (std::shared_ptr<MacroBankProcessor> b = _bank.lock ()) {
		b->restore_snapshot (_after);
	}
}

void
MacroBankCommand::undo ()
{
	if (std::shared_ptr<MacroBankProcessor> b = _bank.lock ()) {
		b->restore_snapshot (_before);
	}
	for (auto const& uv : _undo_values) {
		if (std::shared_ptr<AutomationControl> c = uv.control.lock ()) {
			c->set_value (uv.value, PBD::Controllable::NoGroup);
			if (uv.state != Off) {
				c->set_automation_state (uv.state);
			}
		}
	}
}

void
MacroBankCommand::add_undo_value (std::shared_ptr<AutomationControl> const& c, double value, AutoState state)
{
	if (c) {
		_undo_values.push_back (UndoValue { c, value, state });
	}
}

XMLNode&
MacroBankCommand::get_state () const
{
	XMLNode* node = new XMLNode (X_("MacroBankCommand"));
	node->set_property (X_("name"), name ());
	XMLNode* b = new XMLNode (_before);
	b->set_property (X_("which"), X_("before"));
	node->add_child_nocopy (*b);
	XMLNode* a = new XMLNode (_after);
	a->set_property (X_("which"), X_("after"));
	node->add_child_nocopy (*a);
	return *node;
}
