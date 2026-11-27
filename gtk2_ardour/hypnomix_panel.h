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

/* The Hypnomix panel: the scan -> review -> fix loop of the hypnomix toolkit, inside the editor's sidebar.
 *
 * Scan runs `hypnomix scan` on the saved session (it changes nothing). Each finding is listed with what it
 * proposes; the person approves or skips them one at a time (recorded with `hypnomix fix --decide`), and
 * Apply writes only the approved ones into ONE new snapshot beside the original, which can then be opened.
 * The work is done by share/hypnomix/hypnomix-bridge.sh, so the panel holds no audio logic of its own.
 */

#pragma once

#include <functional>
#include <string>
#include <vector>

#include <ytkmm/box.h>
#include <ytkmm/button.h>
#include <ytkmm/entry.h>
#include <ytkmm/label.h>
#include <ytkmm/liststore.h>
#include <ytkmm/scrolledwindow.h>
#include <ytkmm/textview.h>
#include <ytkmm/treemodel.h>
#include <ytkmm/treeview.h>

#include "pbd/signals.h"

#include "ardour/session_handle.h"

namespace ARDOUR {
	class SystemExec;
}

class HypnomixPanel : public ARDOUR::SessionHandlePtr, public sigc::trackable, public PBD::ScopedConnectionList
{
public:
	HypnomixPanel ();
	~HypnomixPanel ();

	void set_session (ARDOUR::Session*);

	Gtk::Widget& widget () { return _box; }

private:
	struct Columns : public Gtk::TreeModel::ColumnRecord {
		Columns () {
			add (mark); add (severity); add (track); add (where); add (problem);
			add (id); add (fix); add (applies); add (decision); add (seconds);
		}
		Gtk::TreeModelColumn<std::string> mark;
		Gtk::TreeModelColumn<std::string> severity;
		Gtk::TreeModelColumn<std::string> track;
		Gtk::TreeModelColumn<std::string> where;
		Gtk::TreeModelColumn<std::string> problem;
		Gtk::TreeModelColumn<std::string> id;
		Gtk::TreeModelColumn<std::string> fix;
		Gtk::TreeModelColumn<std::string> applies;
		Gtk::TreeModelColumn<std::string> decision;
		Gtk::TreeModelColumn<std::string> seconds;
	};

	typedef std::function<void (bool ok, std::string const& out)> Done;

	std::string session_file () const;
	std::string scan_dir () const;
	std::string bridge () const;
	bool        have_scan () const;

	bool run (std::vector<std::string> const& args, Done done, bool quiet = false);
	void stop ();
	void got_output (std::string, size_t);
	void finished ();
	void log (std::string const&);
	void sensitize ();

	void scan_clicked ();
	void apply_clicked ();
	void decide (std::string const& what);
	void reload ();
	void parse_list (std::string const&);
	void selection_changed ();
	void show_detail ();

	Columns                      _columns;
	Glib::RefPtr<Gtk::ListStore> _model;

	Gtk::VBox           _box;
	Gtk::Label          _status;
	Gtk::Button         _scan_button;
	Gtk::Button         _apply_button;
	Gtk::ScrolledWindow _list_scroller;
	Gtk::TreeView       _list;
	Gtk::Label          _detail;
	Gtk::HBox           _decide_box;
	Gtk::Button         _approve_button;
	Gtk::Button         _skip_button;
	Gtk::Button         _clear_button;
	Gtk::Entry          _note;
	Gtk::ScrolledWindow _log_scroller;
	Gtk::TextView       _log;

	ARDOUR::SystemExec* _proc;
	std::string         _out;
	Done                _done;
	bool                _quiet;
	std::string         _pending;   ///< output after the last newline, logged once its line is complete
	PBD::ScopedConnectionList _proc_connections;
	std::string         _select_after;
};
