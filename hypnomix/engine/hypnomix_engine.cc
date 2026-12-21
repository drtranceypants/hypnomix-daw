/*
 * Hypnomix engine: Ardour's engine with no GUI, driven over MCP.
 *
 * Copyright (C) 2026 Hypnomix contributors
 * Based on headless/load_session.cc (hardour),
 * Copyright (C) 2014-2019 Paul Davis, Robin Gareus.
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

/* What this program does (see hypnomix/engine/README.md):
 *
 *  - starts an audio backend (CoreAudio by default on macOS, "None (Dummy)" for tests)
 *  - loads a session, or creates it with --new (optionally from --template)
 *  - activates the MCP HTTP surface (and the WebSockets surface) without the GTK GUI
 *  - runs a main-thread event loop so surfaces can queue work onto it
 *  - never rolls on load, never saves unless asked (MCP session/save, or --save-on-exit)
 *  - prints machine-readable lines on stdout for a supervisor:
 *      HYPNOMIX-ENGINE READY port=<n> ws=<0|1> backend="..." rate=<sr> session="<dir>" snapshot="<name>" new=<0|1> pid=<pid>
 *      HYPNOMIX-ENGINE ERROR <message>
 *      HYPNOMIX-ENGINE SAVED snapshot="<name>"
 *      HYPNOMIX-ENGINE STOPPED
 *    Everything else (Ardour's log) goes to stderr.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <getopt.h>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <typeinfo>
#ifndef _WIN32
#include <cxxabi.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <pthread.h>
#include <signal.h>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif
#include <glib/gstdio.h>
#include <glibmm.h>

#include "pbd/abstract_ui.h"
#include "pbd/basename.h"
#include "pbd/debug.h"
#include "pbd/error.h"
#include "pbd/failed_constructor.h"
#include "pbd/receiver.h"
#include "pbd/transmitter.h"
#include "pbd/undo.h"
#include "pbd/xml++.h"

#include "ardour/audiofilesource.h"
#include "ardour/rc_configuration.h"
#include "ardour/ardour.h"
#include "ardour/audioengine.h"
#include "ardour/audio_backend.h"
#include "ardour/automation_watch.h"
#include "ardour/control_protocol_manager.h"
#include "ardour/filename_extensions.h"
#include "ardour/location.h"
#include "ardour/revision.h"
#include "ardour/plugin_manager.h"
#include "ardour/hypnomix_version.h"
#include "ardour/route.h"
#include "ardour/session.h"
#include "ardour/solo_control.h"
#include "ardour/template_utils.h"
#include "ardour/types.h"
#include "ardour/utils.h"

#include "control_protocol/control_protocol.h"

#include "pbd/abstract_ui.inc.cc" // instantiate AbstractUI<BaseUI::BaseRequestObject>

using namespace std;
using namespace ARDOUR;
using namespace PBD;

static const char* localedir = LOCALEDIR;

static const char* const MCP_SURFACE_NAME = "MCP HTTP Server (Experimental)";
static const char* const WS_SURFACE_NAME  = "WebSockets Server (Experimental)";

/* temporarily required due to some code design confusion (as in headless/misc.cc) */
#include "ardour/vst_types.h"
int  vstfx_init (void*) { return 0; }
void vstfx_exit () {}
void vstfx_destroy_editor (VSTState*) {}

/* ****************************************************************************
 * supervisor protocol (stdout)
 */

static string
quote (string const& s)
{
	string r = "\"";
	for (char c : s) {
		if (c == '"' || c == '\\') {
			r += '\\';
			r += c;
		} else if (c == '\n') {
			r += "\\n";
		} else {
			r += c;
		}
	}
	return r + "\"";
}

static void
say (string const& line)
{
	/* one line, flushed, so a supervisor reading a pipe sees it at once */
	fprintf (stdout, "HYPNOMIX-ENGINE %s\n", line.c_str ());
	fflush (stdout);
}

static void
fail (string const& msg, int code = EXIT_FAILURE)
{
	string m = msg;
	for (auto& c : m) {
		if (c == '\n') {
			c = ' ';
		}
	}
	say ("ERROR " + m);
	/* _exit, not exit: once the backend and session exist, exit()'s static
	 * destructors race the audio threads (SIGABRT on a destroyed mutex). */
	std::cout.flush ();
	std::cerr.flush ();
	fflush (stdout);
	::_exit (code);
}

/* exit codes when the engine ends by itself (a recovery copy is written first, see recover_and_exit) */
enum SelfExitCode {
	EXIT_AUDIO_HALTED = 3,  /* the audio device was lost or the backend halted */
	EXIT_RATE_CHANGED = 4,  /* the device's sample rate changed under the running session */
	EXIT_FATAL_LOG    = 9,  /* Ardour logged a fatal error */
	EXIT_EXCEPTION    = 70, /* an uncaught exception, on the main loop or any other thread (EX_SOFTWARE) */
	EXIT_PLUGIN_HANG  = 75, /* the plug-in watchdog: a plug-in hung the audio thread (libs/ardour/plugin_manager.cc) */
};

static void recover_and_exit (int code, string const& why);

/* Ardour's log goes to stderr, stdout stays for the protocol lines. */
class EngineLog : public Receiver
{
protected:
	void receive (Transmitter::Channel chn, const char* str)
	{
		const char* prefix = "";
		switch (chn) {
			case Transmitter::Debug:
				return;
			case Transmitter::Info:
				if (!verbose) {
					return;
				}
				prefix = "[INFO]: ";
				break;
			case Transmitter::Warning:
				prefix = "[WARNING]: ";
				break;
			case Transmitter::Error:
				prefix = "[ERROR]: ";
				break;
			case Transmitter::Fatal:
				prefix = "[FATAL]: ";
				break;
			case Transmitter::Throw:
				abort ();
		}
		std::cerr << prefix << str << std::endl;
		if (chn == Transmitter::Fatal) {
			say (string ("ERROR fatal: ") + str);
			recover_and_exit (EXIT_FATAL_LOG, string ("Ardour logged a fatal error: ") + str);
			::_exit (EXIT_FATAL_LOG);
		}
	}

public:
	bool verbose = false;
};

static EngineLog engine_log;

/* ****************************************************************************
 * main-thread event loop
 *
 * Surfaces created on the main thread remember its event loop and queue work
 * onto it (MCP does this for plug-in construction on macOS). Requests from
 * other threads wake the default Glib main context, which main() runs.
 */

class EngineUI : public AbstractUI<BaseUI::BaseRequestObject>
{
public:
	EngineUI ()
		: AbstractUI<BaseUI::BaseRequestObject> ("hypnomix-engine")
	{
		_run_loop_thread = PBD::Thread::self ();
		set_event_loop_for_thread (this);
		m_context   = Glib::MainContext::get_default ();
		_main_loop  = Glib::MainLoop::create (m_context);
		attach_request_source ();
	}

	void run_main () { _main_loop->run (); }
	void quit_main () { _main_loop->quit (); }

protected:
	void do_request (BaseUI::BaseRequestObject* req)
	{
		if (req->type == CallSlot) {
			call_slot (MISSING_INVALIDATOR, req->the_slot);
		} else if (req->type == Quit) {
			quit_main ();
		}
	}
};

/* ****************************************************************************
 * shutdown
 */

static volatile sig_atomic_t quit_requested = 0;
static volatile sig_atomic_t quit_signal    = 0;
static std::atomic<bool>     engine_halted_flag (false);
static string                halt_reason;

static void
on_signal (int sig)
{
	quit_signal    = sig;
	quit_requested = 1;
}

/* SIGTERM/SIGINT/SIGHUP before the session is up (on_signal takes over after the load): end the process
 * as the default action would, but first drop the plug-in load marker. A supervisor that gives up on a
 * slow session load and ends the engine is not a plug-in crash; with the marker left behind, the next
 * start blocklisted whatever plug-in was loading at that moment (Ozone 12 and Nectar 5 this way). */
static void
on_early_quit_signal (int sig)
{
	ARDOUR::PluginManager::load_marker_discard ();
	::signal (sig, SIG_DFL);
	::raise (sig);
}

/* SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE: one line on stderr so a supervisor can tell a crash from a clean
 * exit, then the default action (core/crash report, death by the signal). Async-signal-safe: write () and
 * raise () only; nothing is saved here. */
static void
on_fatal_signal (int sig)
{
	static const char head[] = "[FATAL]: hypnomix-engine crashed: signal ";
	char              line[sizeof (head) + 8];
	size_t            n = sizeof (head) - 1;
	memcpy (line, head, n);
	if (sig >= 100) {
		line[n++] = (char)('0' + (sig / 100) % 10);
	}
	if (sig >= 10) {
		line[n++] = (char)('0' + (sig / 10) % 10);
	}
	line[n++] = (char)('0' + sig % 10);
	line[n++] = '\n';
#ifdef _WIN32
	int w = ::_write (2, line, (unsigned int)n);
#else
	ssize_t w = ::write (STDERR_FILENO, line, n);
#endif
	(void)w;
	/* the load marker was already marked "crashed" by PluginManager's handler, which runs first
	 * (install_crash_marker_handlers, shared with the HypnoDAW app) */
	::signal (sig, SIG_DFL); /* SA_RESETHAND did this already; harmless */
	::raise (sig);
}

#ifdef _WIN32
static BOOL WINAPI
on_console_ctrl (DWORD ctrl_type)
{
	switch (ctrl_type) {
		case CTRL_C_EVENT:
		case CTRL_BREAK_EVENT:
		case CTRL_CLOSE_EVENT:
		case CTRL_SHUTDOWN_EVENT:
			quit_requested = 1;
			return TRUE;
		default:
			return FALSE;
	}
}

static void
install_windows_kit_env ()
{
	wchar_t wpath[32768];
	DWORD   wlen = GetModuleFileNameW (nullptr, wpath, (DWORD)(sizeof (wpath) / sizeof (wpath[0])));
	if (wlen == 0 || wlen >= sizeof (wpath) / sizeof (wpath[0])) {
		return;
	}
	int ulen = WideCharToMultiByte (CP_UTF8, 0, wpath, (int)wlen, nullptr, 0, nullptr, nullptr);
	if (ulen <= 0) {
		return;
	}
	string exe (ulen, '\0');
	WideCharToMultiByte (CP_UTF8, 0, wpath, (int)wlen, &exe[0], ulen, nullptr, nullptr);

	string bin_dir = Glib::path_get_dirname (exe);
	string kit_dir = Glib::path_get_dirname (bin_dir);
	string share   = Glib::build_filename (kit_dir, "share");
	string lib     = Glib::build_filename (kit_dir, "lib");
	if (!Glib::file_test (share, Glib::FILE_TEST_IS_DIR) || !Glib::file_test (lib, Glib::FILE_TEST_IS_DIR)) {
		return;
	}

	g_setenv ("ARDOUR_DATA_PATH", share.c_str (), FALSE);
	g_setenv ("ARDOUR_CONFIG_PATH", share.c_str (), FALSE);
	g_setenv ("ARDOUR_INSTANT_XML_PATH", share.c_str (), FALSE);
	string dll_path = lib + ";" + bin_dir;
	g_setenv ("ARDOUR_DLL_PATH", dll_path.c_str (), FALSE);
	g_setenv ("ARDOUR_BACKEND_PATH", Glib::build_filename (lib, "backends").c_str (), FALSE);
	g_setenv ("ARDOUR_SURFACES_PATH", Glib::build_filename (lib, "surfaces").c_str (), FALSE);
	g_setenv ("ARDOUR_PANNER_PATH", Glib::build_filename (lib, "panners").c_str (), FALSE);
	g_setenv ("VAMP_PATH", Glib::build_filename (lib, "vamp").c_str (), FALSE);
	g_setenv ("LV2_PATH", Glib::build_filename (lib, "LV2").c_str (), FALSE);
}
#endif

static void
install_fatal_signal_handlers ()
{
#ifdef _WIN32
	const int sigs[] = { SIGSEGV, SIGABRT, SIGILL, SIGFPE };
	for (int s : sigs) {
		::signal (s, on_fatal_signal);
	}
#else
	/* an alternate stack, so a stack overflow on the main thread still gets its line */
	static char altstack[64 * 1024];
	stack_t     ss;
	ss.ss_sp    = altstack;
	ss.ss_size  = sizeof (altstack);
	ss.ss_flags = 0;
	sigaltstack (&ss, 0);

	struct sigaction sa;
	memset (&sa, 0, sizeof (sa));
	sa.sa_handler = on_fatal_signal;
	sa.sa_flags   = SA_RESETHAND | SA_ONSTACK;
	sigemptyset (&sa.sa_mask);
	const int sigs[] = { SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE };
	for (int s : sigs) {
		sigaction (s, &sa, 0);
	}
#endif
}

static void
on_engine_halted (const char* reason)
{
	halt_reason = (reason && strlen (reason)) ? reason : "";
	engine_halted_flag.store (true);
	quit_requested = 1;
}

static void
on_access_action (std::string const& group, std::string const& item)
{
	/* a surface asked to quit (e.g. MCP/OSC "Common/Quit") */
	if (group == "Common" && item == "Quit") {
		quit_requested = 1;
	}
}

/* ****************************************************************************
 * recovery copy
 *
 * When the engine ends without being asked (audio device lost, sample rate changed, a plug-in hung the
 * audio thread, a fatal log message, an uncaught exception) it first writes Ardour's pending state,
 * SESSION_DIR/<snapshot>.pending, never the session file itself. The next start of the same session loads
 * it (headless, nobody answers Session::AskAboutPendingState, which means "use it"); a normal save
 * removes it. The write is bounded (HYPNOMIX_RECOVERY_TIMEOUT_MS, default 10000) so a hung plug-in cannot
 * keep the engine from exiting. Never called from the audio thread.
 */

static std::atomic<Session*> live_session (nullptr);
static EngineUI*             main_ui = 0;
static pthread_t             main_thread;
static std::atomic<bool>     main_loop_running (false);

/* who ends the engine: 0 nobody yet, 1 a self-exit (recovering), 2 main ()'s own shutdown */
static std::atomic<int> stopping_by (0);

struct RecoveryWait {
	std::mutex              m;
	std::condition_variable cv;
	bool                    done = false;
	int                     rc   = -1;
};

static string
recovery_file (Session* s)
{
	return Glib::build_filename (s->path (), legalize_for_path (s->snap_name () + pending_suffix));
}

/* Write the recovery copy: on the main loop (the session's own thread) when it runs and we are elsewhere,
 * otherwise on a helper thread while this one waits (so nothing else edits the session meanwhile).
 * Returns a sentence saying where the unsaved work is, or why it could not be kept. */
static string
keep_unsaved_work ()
{
	Session* s = live_session.load ();
	if (!s) {
		return "no session was open, nothing to keep";
	}
	int timeout_ms = 10000;
	if (const char* t = getenv ("HYPNOMIX_RECOVERY_TIMEOUT_MS")) {
		if (atoi (t) > 0) {
			timeout_ms = atoi (t);
		}
	}
	std::shared_ptr<RecoveryWait> w (new RecoveryWait);
	std::function<void ()>        job = [s, w] () {
		int rc = -1;
		try {
			rc = s->save_state ("", true); /* pending: <snapshot>.pending, the session file is not touched */
		} catch (...) {
			rc = -1;
		}
		{
			std::lock_guard<std::mutex> lk (w->m);
			w->rc   = rc;
			w->done = true;
		}
		w->cv.notify_all ();
	};
	const bool on_main = pthread_equal (pthread_self (), main_thread);
	if (on_main || !main_loop_running.load () || !main_ui || !main_ui->call_slot (MISSING_INVALIDATOR, job)) {
		std::thread (job).detach ();
	}
	std::unique_lock<std::mutex> lk (w->m);
	if (!w->cv.wait_for (lk, std::chrono::milliseconds (timeout_ms), [w] { return w->done; })) {
		return "no recovery copy: writing it took longer than " + std::to_string (timeout_ms) + " ms (a plug-in may be hung)";
	}
	if (w->rc != 0) {
		return "no recovery copy: the session could not be written (" + std::to_string (w->rc) + ")";
	}
	return "unsaved work kept in " + quote (recovery_file (s)) + " (the next start of this session loads it; a save removes it)";
}

static void
log_self_exit (int code, string const& why, string const& where)
{
	std::cerr << "[ERROR]: hypnomix-engine exiting with code " << code << ": " << why << "; " << where << std::endl;
	std::cerr.flush ();
	fflush (stdout);
}

/* End the engine by itself: recovery copy, one log line, _exit (code). Returns only when main () is already
 * shutting down normally (the caller then does what it did before); waits for the exit when another
 * self-exit is already writing its recovery copy. */
static void
recover_and_exit (int code, string const& why)
{
	int expected = 0;
	if (!stopping_by.compare_exchange_strong (expected, 1)) {
		if (expected == 2) {
			return;
		}
		for (;;) {
			Glib::usleep (100000); /* the other self-exit ends the process */
		}
	}
	log_self_exit (code, why, keep_unsaved_work ());
	::_exit (code);
}

/* the plug-in watchdog's last step before it ends the engine (libs/ardour/plugin_manager.cc) */
namespace ARDOUR {
extern LIBARDOUR_API void (*hx_plugin_hang_hook) (const char* plugin_id);
}

static void
on_plugin_hang (const char* plugin_id)
{
	recover_and_exit (EXIT_PLUGIN_HANG, string ("a plug-in hung the audio thread (") + (plugin_id ? plugin_id : "") + ")");
}

/* exception guard: an exception nobody caught ends the engine with a recovery copy and exit 70 instead of
 * an abort. On the main loop, glibmm hands it to on_main_loop_exception (inside its catch block); on any
 * other thread (e.g. the MCP service thread) it reaches std::terminate. */
static string
demangle_type (const char* mangled)
{
	if (!mangled) {
		return "(unknown)";
	}
#ifndef _WIN32
	int   status = 0;
	char* dem    = abi::__cxa_demangle (mangled, nullptr, nullptr, &status);
	if (status == 0 && dem) {
		string out (dem);
		free (dem);
		return out;
	}
	if (dem) {
		free (dem);
	}
#endif
	return mangled;
}

static string
current_exception_text ()
{
	try {
		throw;
	} catch (std::exception const& e) {
		return demangle_type (typeid (e).name ()) + ": " + e.what ();
	} catch (Glib::Exception const& e) {
		return demangle_type (typeid (e).name ()) + ": " + e.what ();
	} catch (...) {
#ifndef _WIN32
		if (std::type_info const* ti = abi::__cxa_current_exception_type ()) {
			return demangle_type (ti->name ()) + " (not a std::exception)";
		}
#endif
		return "an exception that is not a std::exception";
	}
}

static void
on_main_loop_exception ()
{
	recover_and_exit (EXIT_EXCEPTION, "uncaught exception on the main loop: " + current_exception_text ());
}

static void
on_terminate ()
{
	const bool main       = pthread_equal (pthread_self (), main_thread);
	const int  stop_state = stopping_by.load ();
	string     what       = "std::terminate was called";
	if (std::current_exception ()) {
		what = "uncaught exception on " + string (main ? "the main thread" : "a worker thread") + ": " + current_exception_text ();
	}
	/* Always log the exception type and message to stderr first, including when
	 * main () is already shutting down (stopping_by == 2) and recover_and_exit ()
	 * returns without logging. */
	std::cerr << "[ERROR]: hypnomix-engine terminate (stopping_by=" << stop_state << "): " << what << std::endl;
	std::cerr.flush ();
	recover_and_exit (EXIT_EXCEPTION, what);
	/* Safety net: recover_and_exit () returns only when stopping_by == 2 (main ()
	 * is already tearing down on quit, after any requested save). Exit 0 instead
	 * of abort () so the app never sees a crash on quit; terminate outside
	 * shutdown is never masked because recover_and_exit () exits 70 above. */
	if (stopping_by.load () == 2) {
		fflush (stdout);
		::_exit (0);
	}
	abort ();
}

/* HYPNOMIX_ENGINE_CHECK_THREADS=1 (tests): the session's own signals for edits (routes added, undo history,
 * markers, state saved) must fire on the main thread, which owns the session; one stderr line per signal
 * that fires elsewhere (e.g. a tool that changes the session on the MCP service thread). */
static void
thread_check (const char* what)
{
	if (!pthread_equal (pthread_self (), main_thread)) {
		std::cerr << "[ERROR]: thread check: " << what << " fired off the main thread" << std::endl;
	}
}

static void
watch_session_threads (Session* s, PBD::ScopedConnectionList& con)
{
	const char* on = getenv ("HYPNOMIX_ENGINE_CHECK_THREADS");
	if (!on || !*on || !strcmp (on, "0")) {
		return;
	}
	s->RouteAdded.connect_same_thread (con, [] (RouteList&) { thread_check ("Session::RouteAdded"); });
	s->StateSaved.connect_same_thread (con, [] (std::string) { thread_check ("Session::StateSaved"); });
	s->history ().Changed.connect_same_thread (con, [] () { thread_check ("UndoHistory::Changed"); });
	s->locations ()->added.connect_same_thread (con, [] (Location*) { thread_check ("Locations::added"); });
	s->locations ()->removed.connect_same_thread (con, [] (Location*) { thread_check ("Locations::removed"); });
	std::cerr << "[INFO]: thread check on" << std::endl;
}

/* HYPNOMIX_ENGINE_TEST_TRIGGER=<file>: tests write one line to <file> to drive a path that needs real
 * hardware or a bug ("halt <reason>": the backend stops, then halts, as CoreAudio does on a device
 * loss or a rate change; "throw": an exception on the main loop; "throw-thread": one on another thread).
 * The file is removed once read. */
static void
check_test_trigger ()
{
	static const char* path = getenv ("HYPNOMIX_ENGINE_TEST_TRIGGER");
	if (!path || !*path || !Glib::file_test (path, Glib::FILE_TEST_IS_REGULAR)) {
		return;
	}
	string cmd;
	try {
		cmd = Glib::file_get_contents (path);
	} catch (...) {
		return;
	}
	g_unlink (path);
	while (!cmd.empty () && (cmd.back () == '\n' || cmd.back () == '\r')) {
		cmd.pop_back ();
	}
	if (cmd.compare (0, 5, "halt ") == 0) {
		const string reason = cmd.substr (5);
		/* the device is gone first (no more process cycles), then the backend reports it */
		std::thread ([reason] () {
			if (std::shared_ptr<AudioBackend> be = AudioEngine::instance ()->current_backend ()) {
				be->stop ();
			}
			AudioEngine::instance ()->halted_callback (reason.c_str ());
		}).detach ();
	} else if (cmd == "throw") {
		throw std::runtime_error ("test exception on the main loop");
	} else if (cmd == "throw-thread") {
		std::thread ([] () { throw std::runtime_error ("test exception on a worker thread"); }).detach ();
	}
}

/* ****************************************************************************
 * ports
 */

static bool port_accepts (uint16_t port);

/* Is anyone listening on 127.0.0.1:port? A plain bind() test is wrong both ways:
 * it fails for a port in TIME_WAIT after our own last run, and with SO_REUSEADDR
 * it can succeed next to a wildcard listener. A listener answers connect(). */
static bool
port_is_free (uint16_t port)
{
	return !port_accepts (port);
}

static bool
port_accepts (uint16_t port)
{
#ifdef _WIN32
	static bool wsa_inited = false;
	if (!wsa_inited) {
		WSADATA wsa;
		if (WSAStartup (MAKEWORD (2, 2), &wsa) == 0) {
			wsa_inited = true;
		}
	}
	SOCKET fd = socket (AF_INET, SOCK_STREAM, 0);
	if (fd == INVALID_SOCKET) {
		return false;
	}
#else
	int fd = socket (AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		return false;
	}
#endif
	struct sockaddr_in a;
	memset (&a, 0, sizeof (a));
	a.sin_family      = AF_INET;
	a.sin_port        = htons (port);
	a.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
	bool ok           = (::connect (fd, (struct sockaddr*)&a, sizeof (a)) == 0);
#ifdef _WIN32
	::closesocket (fd);
#else
	::close (fd);
#endif
	return ok;
}

/* ****************************************************************************
 * surfaces
 */

static ControlProtocolInfo*
find_protocol (string const& name)
{
	for (auto* cpi : ControlProtocolManager::instance ().control_protocol_infos ()) {
		if (cpi->name == name) {
			return cpi;
		}
	}
	return 0;
}

/* (Re)start a surface with our settings, whatever the user's config or the
 * session's saved surface state said. */
static bool
activate_surface (string const& name, int port)
{
	ControlProtocolManager& cpm = ControlProtocolManager::instance ();
	ControlProtocolInfo*    cpi = find_protocol (name);
	if (!cpi) {
		return false;
	}
	XMLNode* node = new XMLNode (("Protocol"));
	node->set_property (("name"), name);
	node->set_property (("active"), true);
	node->set_property (("config"), string ());
	node->set_property (("feedback"), false);
	if (port > 0) {
		node->set_property (("port"), (uint32_t)port);
		node->set_property (("debug-level"), (int32_t)0);
	}
	delete cpi->state;
	cpi->state = node;

	if (cpi->protocol) {
		/* Already running (the user's config or the session asked for it):
		 * reconfigure in place. Deactivating would unload the surface's
		 * module, which is only safe while nothing it created is alive. */
		if (cpi->protocol->set_state (*node, Stateful::loading_state_version)) {
			return false;
		}
		if (!cpi->protocol->active () && cpi->protocol->set_active (true)) {
			return false;
		}
		return cpi->active ();
	}

	if (cpm.activate (*cpi, string ())) {
		return false;
	}
	return cpi->active ();
}

/* Stop the MCP server (join its thread) while this thread keeps running the
 * main loop. MCP may be blocked waiting for the main loop (a plug-in it queued
 * there, see handle_plugin_tool_call); joining its thread from here without
 * draining the loop would deadlock. The protocol object and its module stay
 * loaded (see the note at the end of main). */
/* Pump macOS's main-thread CFRunLoop so JUCE/AU/VST3 plug-ins that dispatch
 * async preset/state restoration or timers via MessageManager/CFRunLoopGetMain()
 * actually execute in this headless engine. */
static inline void
pump_native_runloop (double seconds = 0.0)
{
#ifdef __APPLE__
	CFRunLoopRunInMode (kCFRunLoopDefaultMode, seconds, false);
#else
	(void)seconds;
#endif
}

static void
stop_mcp_draining_main_loop ()
{
	ControlProtocolInfo* cpi = find_protocol (MCP_SURFACE_NAME);
	if (!cpi || !cpi->protocol || !cpi->protocol->active ()) {
		return;
	}
	ControlProtocol*  cp = cpi->protocol;
	std::atomic<bool> done (false);
	std::thread       t ([cp, &done] () {
		cp->set_active (false);
		done.store (true);
	});
	Glib::RefPtr<Glib::MainContext> ctx = Glib::MainContext::get_default ();
	while (!done.load ()) {
		while (ctx->iteration (false)) { }
		pump_native_runloop (0.0);
		Glib::usleep (5000);
	}
	t.join ();
	while (ctx->iteration (false)) { }
	pump_native_runloop (0.0);
}

static void
deactivate_surface (string const& name)
{
	ControlProtocolInfo* cpi = find_protocol (name);
	if (cpi && cpi->protocol) {
		ControlProtocolManager::instance ().deactivate (*cpi);
	}
}

/* ****************************************************************************
 * options
 */

struct Options {
	string backend;
	string device;
	string input_device;
	string output_device;
	string midi_option; /* the backend's MIDI option ("" = the backend's default) */
	string client_name;
	string tmpl;
	uint32_t rate      = 0; /* 0: session's rate, or 48000 for a new session */
	uint32_t buffer    = 0; /* 0: backend default */
	int      port      = 4820;
	bool     websockets = true;
	bool     create    = false;
	bool     save_on_exit = false;
	long     parent_pid = 0;
	bool     hw_opt    = true;
	string   dir;
	string   snapshot;
};

static void
print_version ()
{
	cout << "hypnomix-engine " << HYPNOMIX_ENGINE_VERSION << " (Ardour " << VERSIONSTRING << ", engine " << ARDOUR::revision << ")" << endl;
}

static void
print_help ()
{
	cout << "Usage: hypnomix-engine [OPTIONS] SESSION_DIR [SNAPSHOT]\n"
	     << "       hypnomix-engine [OPTIONS] SESSION_DIR/SNAPSHOT.ardour\n\n"
	     << "Runs the Hypnomix (Ardour) engine with no GUI, controlled over MCP HTTP.\n\n"
	     << "  SESSION_DIR                 session folder\n"
	     << "  SNAPSHOT                    snapshot name without .ardour (default: the folder's name)\n\n"
	     << "  -b, --backend <name>        audio backend (default: "
#ifdef __APPLE__
	     << "\"CoreAudio\""
#elif defined(_WIN32)
	     << "\"PortAudio\""
#else
	     << "\"JACK/Pipewire\""
#endif
	     << "; tests: \"None (Dummy)\")\n"
	     << "  -d, --device <name>         audio device (input and output; CoreAudio default:\n"
	     << "                              the system's default output, no input)\n"
	     << "      --input-device <name>   input device only\n"
	     << "      --output-device <name>  output device only\n"
	     << "      --midi <option>         the backend's MIDI option (CoreAudio: \"CoreMidi\" (default) or \"None\";\n"
	     << "                              Dummy: e.g. \"8 in, 8 out, Loopback\": what goes out on\n"
	     << "                              system:midi_playback_dummy_N comes back one cycle later on\n"
	     << "                              system:midi_capture_dummy_N, for tests)\n"
	     << "  -r, --rate <hz>             sample rate (new sessions; default 48000)\n"
	     << "  -B, --buffer <frames>       buffer size\n"
	     << "  -n, --new                   create the session if it does not exist\n"
	     << "  -t, --template <path|name>  session template for --new\n"
	     << "  -p, --port <n>              MCP HTTP port (default 4820)\n"
	     << "      --no-websockets         do not start the WebSockets surface (port 3818)\n"
	     << "      --save-on-exit          save the session when stopped by SIGTERM/SIGINT\n"
	     << "      --parent-pid <pid>      stop (as on SIGTERM) when process <pid> is gone\n"
	     << "  -c, --name <name>           backend client name (default hypnomix)\n"
	     << "  -D, --debug <flags>         Ardour debug flags (\"-D list\" lists them)\n"
	     << "  -O, --no-hw-optimizations   disable hardware-specific optimizations\n"
	     << "  -V, --verbose               log Ardour's info messages to stderr\n"
	     << "  -v, --version               print the version\n"
	     << "  -h, --help                  print this message\n\n"
	     << "stdout carries only these lines:\n"
	     << "  HYPNOMIX-ENGINE READY port=... ws=... backend=\"...\" rate=... session=\"...\" snapshot=\"...\" new=... pid=...\n"
	     << "  HYPNOMIX-ENGINE ERROR <message>\n"
	     << "  HYPNOMIX-ENGINE SAVED snapshot=\"...\"\n"
	     << "  HYPNOMIX-ENGINE STOPPED\n";
}

/* strict unsigned number: the whole argument, or exit 2 */
static long
parse_number (const char* opt, const char* arg)
{
	char* end = 0;
	errno     = 0;
	long v    = strtol (arg, &end, 10);
	if (errno || !end || end == arg || *end != '\0' || v < 0) {
		print_help ();
		fail (string ("bad number for ") + opt + ": " + quote (arg), 2);
	}
	return v;
}

enum {
	OPT_INPUT_DEVICE = 1000,
	OPT_OUTPUT_DEVICE,
	OPT_NO_WS,
	OPT_SAVE_ON_EXIT,
	OPT_PARENT_PID,
	OPT_MIDI,
};

static void
parse_options (int argc, char* argv[], Options& o)
{
	const char* optstring = "b:d:r:B:nt:p:c:D:OVvh";

	/* clang-format off */
	const struct option longopts[] = {
		{ "backend",             required_argument, 0, 'b' },
		{ "device",              required_argument, 0, 'd' },
		{ "input-device",        required_argument, 0, OPT_INPUT_DEVICE },
		{ "output-device",       required_argument, 0, OPT_OUTPUT_DEVICE },
		{ "midi",                required_argument, 0, OPT_MIDI },
		{ "rate",                required_argument, 0, 'r' },
		{ "buffer",              required_argument, 0, 'B' },
		{ "new",                 no_argument,       0, 'n' },
		{ "template",            required_argument, 0, 't' },
		{ "port",                required_argument, 0, 'p' },
		{ "no-websockets",       no_argument,       0, OPT_NO_WS },
		{ "save-on-exit",        no_argument,       0, OPT_SAVE_ON_EXIT },
		{ "parent-pid",          required_argument, 0, OPT_PARENT_PID },
		{ "name",                required_argument, 0, 'c' },
		{ "debug",               required_argument, 0, 'D' },
		{ "no-hw-optimizations", no_argument,       0, 'O' },
		{ "verbose",             no_argument,       0, 'V' },
		{ "version",             no_argument,       0, 'v' },
		{ "help",                no_argument,       0, 'h' },
		{ 0, 0, 0, 0 }
	};
	/* clang-format on */

#ifdef __APPLE__
	o.backend = "CoreAudio";
#elif defined(_WIN32)
	o.backend = "PortAudio";
#else
	o.backend = "JACK/Pipewire";
#endif
	o.client_name = "hypnomix";

	int c;
	while ((c = getopt_long (argc, argv, optstring, longopts, (int*)0)) != EOF) {
		switch (c) {
			case 'b': o.backend = optarg; break;
			case 'd': o.device = optarg; break;
			case OPT_INPUT_DEVICE: o.input_device = optarg; break;
			case OPT_OUTPUT_DEVICE: o.output_device = optarg; break;
			case OPT_MIDI: o.midi_option = optarg; break;
			case 'r': o.rate = (uint32_t)std::min (parse_number ("--rate", optarg), 1L << 30); break;
			case 'B': o.buffer = (uint32_t)std::min (parse_number ("--buffer", optarg), 1L << 30); break;
			case 'n': o.create = true; break;
			case 't': o.tmpl = optarg; break;
			case 'p': o.port = (int)std::min (parse_number ("--port", optarg), 1L << 20); break;
			case OPT_NO_WS: o.websockets = false; break;
			case OPT_SAVE_ON_EXIT: o.save_on_exit = true; break;
			case OPT_PARENT_PID: o.parent_pid = parse_number ("--parent-pid", optarg); break;
			case 'c': o.client_name = optarg; break;
			case 'D':
				if (PBD::parse_debug_options (optarg)) {
					exit (EXIT_SUCCESS);
				}
				break;
			case 'O': o.hw_opt = false; break;
			case 'V': engine_log.verbose = true; break;
			case 'v': print_version (); exit (EXIT_SUCCESS);
			case 'h': print_help (); exit (EXIT_SUCCESS);
			default:
				print_help ();
				fail ("bad option (see --help)", 2);
		}
	}

	if (optind >= argc) {
		print_help ();
		fail ("missing SESSION_DIR", 2);
	}

	o.dir = argv[optind];
	if (optind + 1 < argc) {
		o.snapshot = argv[optind + 1];
	}
	if (optind + 2 < argc) {
		fail ("too many arguments (see --help)", 2);
	}

	if (o.port < 1 || o.port > 65535) {
		fail ("--port must be 1..65535", 2);
	}
	if (o.rate != 0 && (o.rate < 8000 || o.rate > 768000)) {
		fail ("--rate out of range", 2);
	}
	if (!o.tmpl.empty () && !o.create) {
		fail ("--template needs --new", 2);
	}
}

/* ****************************************************************************
 * engine and session
 */

static void
start_backend (Options const& o, uint32_t rate)
{
	AudioEngine* engine = AudioEngine::instance ();

	if (!engine->set_backend (o.backend, o.client_name, "")) {
		string avail;
		for (auto const* b : engine->available_backends ()) {
			avail += (avail.empty () ? "" : ", ") + string ("\"") + b->name + "\"";
		}
		fail ("cannot use backend " + quote (o.backend) + " (available: " + avail + ")");
	}

	std::shared_ptr<AudioBackend> be = engine->current_backend ();
	if (!be) {
		fail ("no backend");
	}

	/* enumerating also lets backends pick their default devices */
	std::vector<AudioBackend::DeviceStatus> in_devs, out_devs;
	if (be->use_separate_input_and_output_devices ()) {
		in_devs  = be->enumerate_input_devices ();
		out_devs = be->enumerate_output_devices ();
	} else {
		in_devs = out_devs = be->enumerate_devices ();
	}

	/* A name the backend does not list would otherwise only fail later, as
	 * "cannot set sample rate" (CoreAudio accepts any name). */
	auto check_device = [] (std::vector<AudioBackend::DeviceStatus> const& devs, string const& name, string const& what) {
		string avail;
		for (auto const& d : devs) {
			if (d.name == name) {
				return;
			}
			if (avail.find (quote (d.name)) == string::npos) {
				avail += (avail.empty () ? "" : ", ") + quote (d.name);
			}
		}
		fail ("no " + what + " named " + quote (name) + " (available: " + avail + ")");
	};
	if (!o.device.empty ()) {
		std::vector<AudioBackend::DeviceStatus> all = out_devs;
		all.insert (all.end (), in_devs.begin (), in_devs.end ());
		check_device (all, o.device, "audio device");
	}
	if (!o.input_device.empty ()) {
		check_device (in_devs, o.input_device, "input device");
	}
	if (!o.output_device.empty ()) {
		check_device (out_devs, o.output_device, "output device");
	}

	if (!o.device.empty ()) {
		if (be->set_device_name (o.device)) {
			fail ("cannot use device " + quote (o.device));
		}
	}
	if (!o.input_device.empty () && be->set_input_device_name (o.input_device)) {
		fail ("cannot use input device " + quote (o.input_device));
	}
	if (!o.output_device.empty () && be->set_output_device_name (o.output_device)) {
		fail ("cannot use output device " + quote (o.output_device));
	}
	if (o.device.empty () && !be->use_separate_input_and_output_devices () && be->device_name ().empty ()) {
		std::vector<AudioBackend::DeviceStatus> devs = be->enumerate_devices ();
		for (auto const& d : devs) {
			if (d.available) {
				be->set_device_name (d.name);
				break;
			}
		}
	}

	if (!o.midi_option.empty ()) {
		std::vector<string> opts = be->enumerate_midi_options ();
		if (std::find (opts.begin (), opts.end (), o.midi_option) == opts.end ()) {
			string avail;
			for (auto const& m : opts) {
				avail += (avail.empty () ? "" : ", ") + quote (m);
			}
			fail ("no MIDI option " + quote (o.midi_option) + " for backend " + quote (o.backend) + " (available: " + avail + ")", 2);
		}
		if (be->set_midi_option (o.midi_option)) {
			fail ("cannot use MIDI option " + quote (o.midi_option));
		}
	}

	if (engine->set_sample_rate (rate)) {
		fail ("cannot set sample rate " + std::to_string (rate));
	}
	if (o.buffer && engine->set_buffer_size (o.buffer)) {
		fail ("cannot set buffer size " + std::to_string (o.buffer));
	}

	if (be->use_separate_input_and_output_devices ()) {
		std::cerr << "[INFO]: audio devices: input " << quote (be->input_device_name ()) << ", output " << quote (be->output_device_name ()) << std::endl;
	} else if (!be->device_name ().empty ()) {
		std::cerr << "[INFO]: audio device " << quote (be->device_name ()) << std::endl;
	}

	/* A device that never answers can block the backend's start for ever (CoreAudio
	 * inside pcm_start). The CoreAudio backend gives up by itself after
	 * HYPNOMIX_COREAUDIO_START_TIMEOUT (default 20 s); this watchdog covers any
	 * other place a start can block: after HYPNOMIX_ENGINE_START_TIMEOUT seconds
	 * (default 45) it prints an ERROR line and exits. Not for the Dummy backend
	 * (tests), which has no device and may only be slow under load. */
	double watchdog_s = 45.0;
	if (const char* t = getenv ("HYPNOMIX_ENGINE_START_TIMEOUT")) {
		if (atof (t) > 0) {
			watchdog_s = atof (t);
		}
	}
	struct StartWatch {
		std::mutex              m;
		std::condition_variable cv;
		bool                    done = false;
	};
	std::shared_ptr<StartWatch> watch (new StartWatch);
	const string                backend_name = o.backend;
	if (backend_name.find ("Dummy") != string::npos) {
		watch->done = true; /* no device to wait for: never time out a slow start under load */
	}
	std::thread ([watch, watchdog_s, backend_name] () {
		std::unique_lock<std::mutex> lk (watch->m);
		if (!watch->cv.wait_for (lk, std::chrono::duration<double> (watchdog_s), [watch] { return watch->done; })) {
			char secs[32];
			snprintf (secs, sizeof (secs), "%g", watchdog_s);
			fail ("cannot start the audio engine (backend " + quote (backend_name) + "): the audio device did not answer within " + secs + " s");
		}
	}).detach ();

	const int rv = engine->start ();
	{
		std::lock_guard<std::mutex> lk (watch->m);
		watch->done = true;
		watch->cv.notify_all ();
	}
	if (rv != 0) {
		string why;
		if (be->use_separate_input_and_output_devices ()) {
			why = ", input " + quote (be->input_device_name ()) + ", output " + quote (be->output_device_name ());
		}
		fail ("cannot start the audio engine (backend " + quote (o.backend) + why + ")");
	}
}

static string
resolve_template (string const& t)
{
	if (t.empty ()) {
		return t;
	}
	if (Glib::file_test (t, Glib::FILE_TEST_EXISTS)) {
		return t;
	}
	string in_user = Glib::build_filename (ARDOUR::user_template_directory (), t);
	if (Glib::file_test (in_user, Glib::FILE_TEST_EXISTS)) {
		return in_user;
	}
	fail ("template not found: " + quote (t));
	return t;
}

int
main (int argc, char* argv[])
{
	setvbuf (stdout, 0, _IOLBF, 0);
#ifdef _WIN32
	install_windows_kit_env ();
	gchar** utf8_argv = g_win32_get_command_line ();
	int     utf8_argc = utf8_argv ? (int)g_strv_length (utf8_argv) : 0;
#endif
	main_thread = pthread_self ();
	install_fatal_signal_handlers ();
	/* after ours, so it runs first: a crash while a plug-in loads blocklists that plug-in on the next
	 * start (told apart from a kill); then it hands the signal to on_fatal_signal */
	ARDOUR::PluginManager::install_crash_marker_handlers ();
	::signal (SIGINT, on_early_quit_signal);
	::signal (SIGTERM, on_early_quit_signal);
#ifndef _WIN32
	::signal (SIGHUP, on_early_quit_signal);
#endif
	std::set_terminate (&on_terminate);
	Glib::add_exception_handler (sigc::ptr_fun (&on_main_loop_exception));

	Options o;
#ifdef _WIN32
	if (utf8_argv && utf8_argc > 0) {
		parse_options (utf8_argc, utf8_argv, o);
	} else {
		parse_options (argc, argv, o);
	}
	g_strfreev (utf8_argv);
#else
	parse_options (argc, argv, o);
#endif

	/* a state file given instead of a folder: /path/Song/Song.ardour */
	if (o.snapshot.empty () && o.dir.size () > strlen (statefile_suffix) && o.dir.substr (o.dir.size () - strlen (statefile_suffix)) == statefile_suffix && Glib::file_test (o.dir, Glib::FILE_TEST_IS_REGULAR)) {
		o.snapshot = PBD::basename_nosuffix (o.dir);
		o.dir      = Glib::path_get_dirname (o.dir);
	}

	/* absolute session path: surfaces and the supervisor both see it */
	if (!Glib::path_is_absolute (o.dir)) {
		o.dir = Glib::build_filename (Glib::get_current_dir (), o.dir);
	}
	while (o.dir.size () > 1 && (o.dir.back () == '/'
#ifdef _WIN32
	       || o.dir.back () == '\\'
#endif
	       )) {
#ifdef _WIN32
		if (o.dir.size () == 3 && o.dir[1] == ':') {
			break;
		}
#endif
		o.dir.erase (o.dir.size () - 1);
	}
	if (o.snapshot.empty ()) {
		o.snapshot = PBD::basename_nosuffix (o.dir);
	}
	if (o.snapshot.size () > strlen (statefile_suffix) && o.snapshot.substr (o.snapshot.size () - strlen (statefile_suffix)) == statefile_suffix) {
		o.snapshot = o.snapshot.substr (0, o.snapshot.size () - strlen (statefile_suffix));
	}

	const string statefile = Glib::build_filename (o.dir, o.snapshot + statefile_suffix);
	const bool   exists    = Glib::file_test (statefile, Glib::FILE_TEST_EXISTS);
	const bool   is_new    = !exists;

	if (!exists && !o.create) {
		fail ("session not found: " + quote (statefile) + " (use --new to create it)");
	}
	if (exists && !o.tmpl.empty ()) {
		fail ("session exists; --template only applies to a new session");
	}

	/* fail early and clearly if something else (e.g. the GUI) owns the MCP port */
	if (!port_is_free ((uint16_t)o.port)) {
		fail ("MCP port " + std::to_string (o.port) + " is already in use");
	}
	if (o.websockets && !port_is_free (3818)) {
		std::cerr << "[WARNING]: WebSockets port 3818 is in use; continuing without WebSockets" << std::endl;
		o.websockets = false;
	}

	const string tmpl = resolve_template (o.tmpl);

	if (!ARDOUR::init (o.hw_opt, localedir)) {
		fail ("Ardour failed to initialize");
	}

	/* the GUI turns these on at startup (ardour_ui.cc); without them no peak file is ever built, and every
	 * waveform a client asks for (region_get_peaks) comes back as silence */
	ARDOUR::AudioFileSource::set_build_peakfiles (true);
	ARDOUR::AudioFileSource::set_build_missing_peakfiles (true);

	/* undo depth: Ardour keeps 20 steps; the DAW view and the Assistant keep longer histories */
	if (ARDOUR::Config->get_history_depth () < 200) {
		ARDOUR::Config->set_history_depth (200);
	}
	if (ARDOUR::Config->get_saved_history_depth () < 200) {
		ARDOUR::Config->set_saved_history_depth (200);
	}

	engine_log.listen_to (warning);
	engine_log.listen_to (error);
	engine_log.listen_to (fatal);
	engine_log.listen_to (info);

	EngineUI* ui = new EngineUI ();
	main_ui      = ui;
	SessionEvent::create_per_thread_pool ("hypnomix-engine", 512);

	uint32_t rate = o.rate;
	if (exists) {
		float        sr = 0;
		SampleFormat sf;
		string       pv;
		if (Session::get_info_from_path (statefile, sr, sf, pv) != 0) {
			/* minimal or hand-written state files may lack the sample format;
			 * the sample rate is all the engine needs here */
			if (sr <= 0) {
				fail ("cannot read session: " + quote (statefile));
			}
			std::cerr << "[WARNING]: incomplete session header in " << statefile << "; using its sample rate " << sr << std::endl;
		}
		if (o.rate && o.rate != (uint32_t)sr) {
			std::cerr << "[WARNING]: --rate " << o.rate << " ignored; the session runs at " << sr << std::endl;
		}
		rate = (uint32_t)sr;
	} else if (rate == 0) {
		rate = 48000;
	}

	start_backend (o, rate);

	Session* s = 0;
	try {
		if (is_new) {
			BusProfile bus_profile;
			bus_profile.master_out_channels = 2;
			s = new Session (*AudioEngine::instance (), o.dir, o.snapshot, &bus_profile, tmpl, false, rate);
		} else {
			s = new Session (*AudioEngine::instance (), o.dir, o.snapshot);
		}
	} catch (failed_constructor& e) {
		fail (string ("cannot ") + (is_new ? "create" : "load") + " session " + quote (statefile) + ": " + e.what ());
	} catch (AudioEngine::PortRegistrationFailure& e) {
		fail (string ("port registration failed: ") + e.what ());
	} catch (std::exception& e) {
		fail (string ("exception: ") + e.what ());
	} catch (...) {
		fail ("unknown exception while opening the session");
	}
	if (!s) {
		fail ("no session");
	}

	/* Auto-heal orphaned upstream/downstream solo counters saved in stale snapshots
	 * (e.g. a return bus with soloed-by-upstream="1" while zero tracks are self-soloed).
	 * Runs synchronously before attaching the session to the audio engine. */
	if (std::shared_ptr<RouteList const> routes = s->get_routes ()) {
		bool any_explicit_solo = false;
		bool any_implicit_solo = false;
		for (auto const& r : *routes) {
			if (!r || r->is_master () || r->is_monitor () || r->is_auditioner ()) {
				continue;
			}
			std::shared_ptr<SoloControl> sc = r->solo_control ();
			if (!sc) {
				continue;
			}
			if (sc->soloed_by_self_or_masters ()) {
				any_explicit_solo = true;
			}
			if (sc->soloed_by_others_upstream () > 0 || sc->soloed_by_others_downstream () > 0) {
				any_implicit_solo = true;
			}
		}
		if (!any_explicit_solo && any_implicit_solo) {
			std::cerr << "[WARNING]: reconciled orphaned upstream/downstream solo state on session load" << std::endl;
			for (auto const& r : *routes) {
				if (r && !r->is_auditioner ()) {
					r->clear_all_solo_state ();
				}
			}
		}
	}

	AudioEngine::instance ()->set_session (s);
	AutomationWatch::instance ().set_session (s);
	live_session.store (s);
	main_loop_running.store (true); /* from here the main thread serves queued work (the waits below iterate it too) */
	ARDOUR::hx_plugin_hang_hook = &on_plugin_hang;

	PBD::ScopedConnectionList con;
	BasicUI::AccessAction.connect_same_thread (con, std::bind (&on_access_action, std::placeholders::_1, std::placeholders::_2));
	AudioEngine::instance ()->Halted.connect_same_thread (con, std::bind (&on_engine_halted, std::placeholders::_1));
	watch_session_threads (s, con);

	signal (SIGINT, on_signal);
	signal (SIGTERM, on_signal);
#ifdef _WIN32
	SetConsoleCtrlHandler (on_console_ctrl, TRUE);
#else
	signal (SIGHUP, on_signal);
	signal (SIGPIPE, SIG_IGN);
#endif

	/* never roll on load, whatever the session asked for */
	if (s->transport_rolling ()) {
		s->request_stop ();
	}

	/* surfaces: MCP (required) and WebSockets (optional) */
	if (!activate_surface (MCP_SURFACE_NAME, o.port)) {
		fail ("MCP HTTP surface failed to start on port " + std::to_string (o.port));
	}
	bool ws = false;
	if (o.websockets) {
		ws = activate_surface (WS_SURFACE_NAME, 0);
		if (!ws) {
			std::cerr << "[WARNING]: WebSockets surface did not start" << std::endl;
			deactivate_surface (WS_SURFACE_NAME);
		}
	}

	/* wait until MCP accepts connections (it binds in its own thread) */
	bool listening = false;
	for (int i = 0; i < 100 && !listening; ++i) {
		/* let queued main-loop work and macOS CFRunLoop plug-in callbacks run while waiting */
		while (Glib::MainContext::get_default ()->iteration (false)) { }
		pump_native_runloop (0.0);
		listening = port_accepts ((uint16_t)o.port);
		if (!listening) {
			Glib::usleep (50000);
		}
	}
	if (!listening) {
		fail ("MCP HTTP surface is not accepting connections on port " + std::to_string (o.port));
	}

	/* let the process thread run a few cycles (after any pending locate) before READY: play-mode
	 * automation is applied by the process cycle, not by loading, so without this an automated fader
	 * read right after READY shows its stored value for ~0.1 s (tests/save_reopen_test.py) */
	{
		AudioEngine* const ae   = AudioEngine::instance ();
		const samplecnt_t  need = 4 * (samplecnt_t) ae->samples_per_cycle ();
		samplecnt_t        from = -1;
		for (int i = 0; i < 200; ++i) {
			const samplecnt_t now = ae->processed_samples ();
			if (from < 0 || now < from || s->locate_pending ()) {
				from = now;
			} else if (now >= from + need) {
				break;
			}
			while (Glib::MainContext::get_default ()->iteration (false)) { }
			pump_native_runloop (0.0);
			Glib::usleep (10000);
		}
	}
	pump_native_runloop (0.01);

#ifdef _WIN32
	const long self_pid = static_cast<long> (_getpid ());
#else
	const long self_pid = static_cast<long> (getpid ());
#endif
	say ("READY port=" + std::to_string (o.port) + " ws=" + (ws ? "1" : "0") + " backend=" + quote (o.backend) + " rate=" + std::to_string (s->nominal_sample_rate ()) + " session=" + quote (o.dir) + " snapshot=" + quote (o.snapshot) + " new=" + (is_new ? "1" : "0") + " pid=" + std::to_string (self_pid));

	/* poll the quit flag from the main loop (signal handlers only set it) */
	/* --parent-pid: the app that started us is gone (killed, crashed): stop as on SIGTERM, so no orphan
	 * engine keeps the session and the MCP port */
	const long parent = o.parent_pid;
#ifdef _WIN32
	HANDLE parent_handle = nullptr;
	if (parent > 0) {
		parent_handle = OpenProcess (SYNCHRONIZE, FALSE, static_cast<DWORD> (parent));
		if (parent_handle == nullptr && GetLastError () == ERROR_INVALID_PARAMETER) {
			quit_requested = 1;
		}
	}
	Glib::signal_timeout ().connect ([ui, parent_handle] () {
		check_test_trigger ();
		if (parent_handle != nullptr && WaitForSingleObject (parent_handle, 0) == WAIT_OBJECT_0) {
			quit_requested = 1;
		}
		if (quit_requested) {
			ui->quit_main ();
			return false;
		}
		return true;
	}, 100);
#else
	Glib::signal_timeout ().connect ([ui, parent] () {
		check_test_trigger ();
		if (parent > 0 && (kill ((pid_t) parent, 0) != 0 && errno == ESRCH)) {
			quit_requested = 1;
		}
		if (quit_requested) {
			ui->quit_main ();
			return false;
		}
		return true;
	}, 100);
#endif

#ifdef __APPLE__
	/* Pump macOS CFRunLoop on the main thread (~60 Hz) so JUCE/AU/VST3 plug-ins
	 * (e.g. ROLI Equator2, ROLI Studio Player) complete async state loads & timers. */
	Glib::signal_timeout ().connect ([] () {
		pump_native_runloop (0.0);
		return true;
	}, 16);
#endif

	try {
		ui->run_main ();
	} catch (...) {
		on_main_loop_exception ();
	}
	main_loop_running.store (false);
#ifdef _WIN32
	if (parent_handle != nullptr) {
		CloseHandle (parent_handle);
		parent_handle = nullptr;
	}
#endif

	/* from here main () ends the engine; a self-exit already writing its recovery copy ends it first */
	{
		int expected = 0;
		if (!stopping_by.compare_exchange_strong (expected, 2)) {
			for (;;) {
				Glib::usleep (100000);
			}
		}
	}

	if (engine_halted_flag.load ()) {
		say ("ERROR audio engine halted" + (halt_reason.empty () ? string () : ": " + halt_reason));
		/* CoreAudio: "Sample Rate Changed." (coreaudio_backend.cc sample_rate_callback) */
		const bool rate = halt_reason.find ("Sample Rate") != string::npos;
		const int  halt_code = rate ? EXIT_RATE_CHANGED : EXIT_AUDIO_HALTED;
		log_self_exit (halt_code,
		               (rate ? "the audio device's sample rate changed" : "the audio device was lost or the audio engine halted") + (halt_reason.empty () ? string () : " (" + halt_reason + ")"),
		               keep_unsaved_work ());
		/* no teardown: Session::destroy () removes the pending state it would leave behind */
		::_exit (halt_code);
	}

	/* Stop MCP BEFORE saving on exit so in-flight MCP mutations cannot race save_state(). */
	con.drop_connections ();

	/* MCP requests still in flight may be waiting on the main loop, which no
	 * longer runs: drain it while the MCP server thread is stopped. */
	stop_mcp_draining_main_loop ();

	int rv = EXIT_SUCCESS;
	if (o.save_on_exit) {
		if (s->save_state ("") == 0) {
			say ("SAVED snapshot=" + quote (o.snapshot));
		} else {
			say ("ERROR save failed");
			rv = EXIT_FAILURE;
		}
	}

	/* Do not deactivate the surfaces here: deactivation unloads a surface's
	 * module, and objects it created (e.g. a plug-in added over MCP, whose
	 * shared_ptr control block lives in that module) are still owned by the
	 * session. Session::destroy() drops the protocols first, without
	 * unloading; ARDOUR::cleanup() unloads the modules after the session is gone. */

	AutomationWatch::instance ().set_session (0);
	AudioEngine::instance ()->remove_session ();
	ARDOUR::hx_plugin_hang_hook = 0;
	live_session.store (nullptr);
	delete s;
	AudioEngine::instance ()->stop ();

	ARDOUR::cleanup ();
	delete ui;

	say ("STOPPED");
	return rv;
}
