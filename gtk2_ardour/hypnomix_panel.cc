/*
 * Copyright (C) 2026 Dr. Trance and hypnomix contributors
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

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>

#include <ytkmm/stock.h>

#include "pbd/file_utils.h"

#include "ardour/filesystem_paths.h"
#include "ardour/session.h"
#include "ardour/system_exec.h"

#include "gtkmm2ext/gui_thread.h"

#include "ardour_message.h"
#include "ardour_ui.h"
#include "hypnomix_panel.h"

#include "pbd/i18n.h"

using namespace std;
using namespace Gtk;
using namespace ARDOUR;

static string const status_marker = "@@status ";

HypnomixPanel::HypnomixPanel ()
	: _scan_button (_("Scan"))
	, _apply_button (_("Apply approved"))
	, _approve_button (_("Approve"))
	, _skip_button (_("Skip"))
	, _clear_button (_("Undecide"))
	, _proc (0)
	, _quiet (false)
{
	_model = ListStore::create (_columns);
	_list.set_model (_model);
	_list.append_column ("", _columns.mark);
	_list.append_column (_("Level"), _columns.severity);
	_list.append_column (_("Track"), _columns.track);
	_list.append_column (_("Where"), _columns.where);
	_list.append_column (_("Finding"), _columns.problem);
	_list.set_headers_visible (true);
	_list.set_tooltip_column (4);
	_list.get_selection ()->signal_changed ().connect (sigc::mem_fun (*this, &HypnomixPanel::selection_changed));
	_list_scroller.add (_list);
	_list_scroller.set_policy (POLICY_AUTOMATIC, POLICY_AUTOMATIC);

	HBox* top = manage (new HBox (false, 4));
	top->pack_start (_scan_button, false, false);
	top->pack_start (_apply_button, false, false);
	_status.set_alignment (0, 0.5);
	_status.set_ellipsize (Pango::ELLIPSIZE_END);

	_detail.set_alignment (0, 0);
	_detail.set_line_wrap (true);
	_detail.set_selectable (true);
	_detail.set_size_request (150, -1);

	_note.set_tooltip_text (_("Optional note saved with the decision (why, or what to change)"));
	_decide_box.set_spacing (4);
	_decide_box.pack_start (_approve_button, false, false);
	_decide_box.pack_start (_skip_button, false, false);
	_decide_box.pack_start (_clear_button, false, false);

	_log.set_editable (false);
	_log.set_wrap_mode (WRAP_WORD_CHAR);
	_log_scroller.add (_log);
	_log_scroller.set_policy (POLICY_AUTOMATIC, POLICY_AUTOMATIC);
	_log_scroller.set_size_request (-1, 90);

	_box.set_spacing (4);
	_box.set_border_width (4);
	_box.pack_start (*top, false, false);
	_box.pack_start (_status, false, false);
	_box.pack_start (_list_scroller, true, true);
	_box.pack_start (_detail, false, false);
	_box.pack_start (_note, false, false);
	_box.pack_start (_decide_box, false, false);
	_box.pack_start (_log_scroller, false, false);

	_scan_button.signal_clicked ().connect (sigc::mem_fun (*this, &HypnomixPanel::scan_clicked));
	_apply_button.signal_clicked ().connect (sigc::mem_fun (*this, &HypnomixPanel::apply_clicked));
	_approve_button.signal_clicked ().connect (sigc::bind (sigc::mem_fun (*this, &HypnomixPanel::decide), "approve"));
	_skip_button.signal_clicked ().connect (sigc::bind (sigc::mem_fun (*this, &HypnomixPanel::decide), "skip"));
	_clear_button.signal_clicked ().connect (sigc::bind (sigc::mem_fun (*this, &HypnomixPanel::decide), "clear"));

	_box.show_all ();
	sensitize ();
}

HypnomixPanel::~HypnomixPanel ()
{
	drop_connections ();
	stop ();
}

void
HypnomixPanel::set_session (Session* s)
{
	/* a run started for the previous session must not report into this one */
	stop ();
	SessionHandlePtr::set_session (s);
	_model->clear ();
	_detail.set_text ("");
	if (!_session) {
		_status.set_text ("");
	} else if (have_scan ()) {
		reload ();
	} else {
		_status.set_text (_("No scan yet. Scan reads the saved session and changes nothing."));
	}
	sensitize ();
}

string
HypnomixPanel::session_file () const
{
	return Glib::build_filename (_session->path (), _session->snap_name () + ".ardour");
}

string
HypnomixPanel::scan_dir () const
{
	return Glib::build_filename (_session->path (), "hypnomix", "scan-" + _session->snap_name ());
}

bool
HypnomixPanel::have_scan () const
{
	return _session && Glib::file_test (Glib::build_filename (scan_dir (), "findings.json"), Glib::FILE_TEST_EXISTS);
}

string
HypnomixPanel::bridge () const
{
	string p;
	if (PBD::find_file (ardour_data_search_path (), Glib::build_filename ("hypnomix", "hypnomix-bridge.sh"), p)) {
		return p;
	}
	return "";
}

void
HypnomixPanel::sensitize ()
{
	bool idle = _session && !_proc;
	bool row  = idle && _list.get_selection ()->count_selected_rows () > 0;
	_scan_button.set_sensitive (idle);
	_apply_button.set_sensitive (idle && have_scan ());
	_approve_button.set_sensitive (row);
	_skip_button.set_sensitive (row);
	_clear_button.set_sensitive (row);
	_note.set_sensitive (row);
}

void
HypnomixPanel::log (string const& s)
{
	Glib::RefPtr<TextBuffer> b = _log.get_buffer ();
	b->insert (b->end (), s);
	_log.scroll_to (b->get_insert ());
	TextIter e = b->end ();
	_log.scroll_to (e);
}

/* run the bridge with these arguments; `done` gets the whole output once it has exited */
bool
HypnomixPanel::run (vector<string> const& args, Done done, bool quiet)
{
	if (_proc || !_session) {
		/* one bridge process at a time: the buttons are insensitive while one runs */
		return false;
	}
	string b = bridge ();
	if (b.empty ()) {
		log (_("hypnomix-bridge.sh is missing from the data folder (share/hypnomix)\n"));
		return false;
	}
	/* args are free()d in ~SystemExec */
	char** argp = (char**) calloc (args.size () + 3, sizeof (char*));
	argp[0] = strdup ("/bin/sh");
	argp[1] = strdup (b.c_str ());
	for (size_t i = 0; i < args.size (); ++i) {
		argp[i + 2] = strdup (args[i].c_str ());
	}
	_out.clear ();
	_pending.clear ();
	_done  = done;
	_quiet = quiet;
	_proc = new ARDOUR::SystemExec ("/bin/sh", argp, true);
	_proc->ReadStdout.connect (_proc_connections, invalidator (*this), std::bind (&HypnomixPanel::got_output, this, std::placeholders::_1, std::placeholders::_2), gui_context ());
	_proc->Terminated.connect (_proc_connections, invalidator (*this), std::bind (&HypnomixPanel::finished, this), gui_context ());
	if (_proc->start (SystemExec::MergeWithStdin)) {
		_proc_connections.drop_connections ();
		delete _proc;
		_proc = 0;
		log (_("could not start hypnomix\n"));
		_done = 0;
		sensitize ();
		return false;
	}
	sensitize ();
	return true;
}

/* forget the running process: no callback of it runs any more */
void
HypnomixPanel::stop ()
{
	_proc_connections.drop_connections ();
	_done = 0;
	if (_proc) {
		_proc->terminate ();
		delete _proc;
		_proc = 0;
	}
}

void
HypnomixPanel::got_output (string s, size_t)
{
	_out += s;
	/* scan and apply stream their progress; `list` output is parsed, not shown.
	 * Log whole lines only: a pipe chunk can end inside a UTF-8 character, which GTK refuses. */
	if (_quiet) {
		return;
	}
	_pending += s;
	string::size_type nl = _pending.rfind ('\n');
	if (nl != string::npos) {
		string lines = _pending.substr (0, nl + 1);
		_pending.erase (0, nl + 1);
		lines.erase (std::remove (lines.begin (), lines.end (), '\r'), lines.end ());
		size_t m = lines.find (status_marker);
		if (m != string::npos) {
			lines.erase (m);
		}
		if (g_utf8_validate (lines.c_str (), lines.size (), 0)) {
			log (lines);
		}
	}
}

void
HypnomixPanel::finished ()
{
	_proc_connections.drop_connections ();
	delete _proc;
	_proc = 0;
	if (!_quiet && !_pending.empty () && _pending.find (status_marker) == string::npos
	    && g_utf8_validate (_pending.c_str (), _pending.size (), 0)) {
		log (_pending + "\n");
	}
	_pending.clear ();
	bool ok = false;
	string::size_type m = _out.rfind (status_marker);
	if (m != string::npos) {
		ok = atoi (_out.c_str () + m + status_marker.size ()) == 0;
		_out.erase (m);
	}
	Done d = _done;
	_done = 0;
	if (d && _session) {
		d (ok, _out);
	}
	sensitize ();
}

void
HypnomixPanel::scan_clicked ()
{
	if (!_session) {
		return;
	}
	if (_session->dirty ()) {
		ArdourMessageDialog msg (_("Hypnomix scans the saved session. Save it now?"), false, MESSAGE_QUESTION, BUTTONS_YES_NO, true);
		if (msg.run () != RESPONSE_YES) {
			return;
		}
		if (ARDOUR_UI::instance ()->save_state_canfail ("", false)) {
			log (_("saving failed: nothing scanned\n"));
			return;
		}
	}
	_model->clear ();
	_status.set_text (_("Scanning… (this reads every track; it can take a few minutes)"));
	log (string_compose ("scan %1\n", session_file ()));
	vector<string> a;
	a.push_back ("scan");
	a.push_back (session_file ());
	a.push_back (scan_dir ());
	run (a, [this] (bool ok, string const&) {
		if (ok) {
			reload ();
		} else {
			_status.set_text (_("The scan stopped: see the log below."));
		}
	});
}

void
HypnomixPanel::reload ()
{
	vector<string> a;
	a.push_back ("list");
	a.push_back (scan_dir ());
	run (a, [this] (bool ok, string const& out) {
		/* the status line can be lost when the pipe closes at once; rows that parse are the answer */
		if (ok || out.find ('\t') != string::npos) {
			parse_list (out);
		} else {
			log (out);
			_status.set_text (_("Could not read the scan: see the log below."));
		}
	}, true);
}

static string
mark_for (string const& d)
{
	if (d == "approve") return "✓";
	if (d == "skip") return "✗";
	if (d == "change") return "✎";
	return "";
}

void
HypnomixPanel::parse_list (string const& out)
{
	string keep_id;
	TreeModel::iterator sel = _list.get_selection ()->get_selected ();
	if (sel) {
		keep_id = (*sel)[_columns.id];
	}
	string after = _select_after;
	_select_after.clear ();
	bool select_next = false;
	_model->clear ();
	istringstream in (out);
	string line;
	size_t n = 0, approved = 0, undecided = 0;
	while (getline (in, line)) {
		vector<string> f;
		string::size_type a = 0, b;
		while ((b = line.find ('\t', a)) != string::npos) {
			f.push_back (line.substr (a, b - a));
			a = b + 1;
		}
		f.push_back (line.substr (a));
		if (f.size () < 9) {
			continue;
		}
		/* id severity applies decision track where problem fix seconds */
		TreeModel::Row r = *_model->append ();
		r[_columns.id]       = f[0];
		r[_columns.severity] = f[1];
		r[_columns.applies]  = f[2];
		r[_columns.decision] = f[3];
		r[_columns.track]    = f[4];
		r[_columns.where]    = f[5];
		r[_columns.problem]  = f[6];
		r[_columns.fix]      = f[7];
		r[_columns.seconds]  = f[8];
		r[_columns.mark]     = mark_for (f[3]);
		++n;
		approved += f[3] == "approve";
		undecided += f[3].empty ();
		if (select_next || (after.empty () && f[0] == keep_id)) {
			_list.get_selection ()->select (r);
			_list.scroll_to_row (_model->get_path (r));
			select_next = false;
		}
		if (!after.empty () && f[0] == after) {
			/* move on to the next finding, as the review does */
			select_next = true;
		}
	}
	if (n == 0) {
		_status.set_text (_("The scan found nothing to fix."));
	} else {
		_status.set_text (string_compose (_("%1 findings: %2 approved, %3 to decide"), n, approved, undecided));
	}
	show_detail ();
	sensitize ();
}

void
HypnomixPanel::selection_changed ()
{
	show_detail ();
	sensitize ();
	TreeModel::iterator i = _list.get_selection ()->get_selected ();
	if (!i || !_session) {
		return;
	}
	string sec = (*i)[_columns.seconds];
	if (!sec.empty ()) {
		_session->request_locate ((samplepos_t) (atof (sec.c_str ()) * _session->sample_rate ()), false, MustStop);
	}
}

void
HypnomixPanel::show_detail ()
{
	TreeModel::iterator i = _list.get_selection ()->get_selected ();
	if (!i) {
		_detail.set_text ("");
		return;
	}
	string applies = (*i)[_columns.applies];
	string how;
	if (applies == "set") {
		how = _("Apply writes this into the new snapshot.");
	} else if (applies == "audio") {
		how = _("Apply writes a new audio file; the recording is never changed.");
	} else if (applies == "manual") {
		how = _("To do by hand: Apply lists it.");
	} else {
		how = _("Information only.");
	}
	string problem = (*i)[_columns.problem];
	string fix     = (*i)[_columns.fix];
	_detail.set_text (problem + "\n→ " + fix + "\n" + how);
}

void
HypnomixPanel::decide (string const& what)
{
	TreeModel::iterator i = _list.get_selection ()->get_selected ();
	if (!i) {
		return;
	}
	vector<string> a;
	a.push_back ("decide");
	a.push_back (scan_dir ());
	string id = (*i)[_columns.id];
	a.push_back (id);
	a.push_back (what);
	_select_after = id;
	a.push_back (_note.get_text ());
	_note.set_text ("");
	run (a, [this] (bool ok, string const& out) {
		if (!ok) {
			log (out);
		}
		reload ();
	}, true);
}

void
HypnomixPanel::apply_clicked ()
{
	if (!_session) {
		return;
	}
	string name = _session->snap_name () + " (hypnomix)";
	for (int k = 2; Glib::file_test (Glib::build_filename (_session->path (), name + ".ardour"), Glib::FILE_TEST_EXISTS); ++k) {
		name = string_compose ("%1 (hypnomix %2)", _session->snap_name (), k);
	}
	string out = Glib::build_filename (_session->path (), name + ".ardour");
	_status.set_text (_("Applying the approved findings into a new snapshot…"));
	log (string_compose ("apply → %1\n", out));
	vector<string> a;
	a.push_back ("apply");
	a.push_back (scan_dir ());
	a.push_back (out);
	string path = _session->path ();
	run (a, [this, name, out, path] (bool ok, string const&) {
		if (!Glib::file_test (out, Glib::FILE_TEST_EXISTS)) {
			_status.set_text (_("Nothing was written: see the log below."));
			return;
		}
		if (ok) {
			_status.set_text (string_compose (_("Written: snapshot \"%1\" (your session is unchanged)"), name));
		} else {
			_status.set_text (string_compose (_("Written: snapshot \"%1\", but some approved items failed: see the log"), name));
		}
		ArdourMessageDialog msg (string_compose (_("The approved fixes are in a new snapshot, \"%1\".\nOpen it now? (Your current snapshot is not changed.)"), name),
		                         false, MESSAGE_QUESTION, BUTTONS_YES_NO, true);
		if (msg.run () == RESPONSE_YES) {
			/* after this callback returns: loading replaces the session this panel is showing */
			Glib::signal_idle ().connect_once ([path, name] () { ARDOUR_UI::instance ()->load_session (path, name); });
		}
	});
}
