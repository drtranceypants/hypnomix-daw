/*
 * HypnoMix Studio: Windows native floating VST3 plug-in editor windows (Win32 HWND).
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "hx_plugin_editor.h"

#if defined(PLATFORM_WINDOWS) || defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <glib.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "pbd/event_loop.h"
#include "pbd/signals.h"

#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"

#ifdef VST3_SUPPORT
#include "ardour/vst3_plugin.h"
#endif

namespace {

struct WinEditorRecord {
	HWND                            hwnd       = nullptr;
	uint64_t                        generation = 0;
	std::string                     title;
	int                             width      = 0;
	int                             height     = 0;
	bool                            is_vst3    = false;
	bool                            resizable  = false;
	bool                            closing    = false;
	DWORD                           style      = 0;
	DWORD                           ex_style   = 0;
	std::shared_ptr<ARDOUR::Plugin> plugin;
	PBD::ScopedConnection           drop_conn;
	PBD::ScopedConnection           resize_conn;
};

struct HxWinWindowCtx {
	ARDOUR::PluginInsert* key = nullptr;
	uint64_t              gen = 0;
};

static std::mutex                                                        g_win_mu;
static std::map<ARDOUR::PluginInsert*, std::unique_ptr<WinEditorRecord>> g_win_editors;
static uint64_t                                                          g_win_next_gen = 1;
static std::atomic<PBD::EventLoop*>                                      g_win_event_loop{ nullptr };
static std::atomic<DWORD>                                                g_win_main_tid{ 0 };
static guint                                                             g_win_pump_id = 0;
static bool                                                              g_win_class_registered = false;

static const wchar_t* kHxPluginWndClass = L"HypnoMixPluginEditorWindow";

static std::wstring
utf8_to_wide (std::string const& s)
{
	if (s.empty ()) {
		return std::wstring ();
	}
	int n = MultiByteToWideChar (CP_UTF8, 0, s.c_str (), -1, nullptr, 0);
	if (n <= 1) {
		return std::wstring ();
	}
	std::wstring out (static_cast<size_t> (n - 1), L'\0');
	MultiByteToWideChar (CP_UTF8, 0, s.c_str (), -1, &out[0], n);
	return out;
}

static void
stop_win_pump_locked ()
{
	if (g_win_pump_id != 0 && g_win_editors.empty ()) {
		g_source_remove (g_win_pump_id);
		g_win_pump_id = 0;
	}
}

static gboolean
hx_win_pump_cb (gpointer)
{
	const DWORD deadline = GetTickCount () + 4;
	MSG msg;
	for (int i = 0; i < 64 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i) {
		TranslateMessage (&msg);
		DispatchMessageW (&msg);
		if (GetTickCount () >= deadline) {
			break;
		}
	}
	return G_SOURCE_CONTINUE;
}

static const UINT_PTR kHxModalGlibTimerId = 0x48580001;
static bool           g_in_win_modal_glib  = false;

static void
hx_win_pump_glib_once ()
{
	if (g_in_win_modal_glib) {
		return;
	}
	g_in_win_modal_glib = true;
	GMainContext* ctx = g_main_context_default ();
	if (ctx && g_main_context_acquire (ctx)) {
		for (int i = 0; i < 16 && g_main_context_iteration (ctx, FALSE); ++i) { }
		g_main_context_release (ctx);
	}
	g_in_win_modal_glib = false;
}

static void
ensure_win_pump_locked ()
{
	if (g_win_pump_id == 0 && !g_win_editors.empty ()) {
		g_win_pump_id = g_timeout_add (16, hx_win_pump_cb, nullptr);
	}
}

static void
teardown_win_record (WinEditorRecord& rec)
{
	rec.drop_conn.disconnect ();
	rec.resize_conn.disconnect ();
#ifdef VST3_SUPPORT
	if (rec.is_vst3) {
		if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (rec.plugin)) {
			vst3->close_view (); /* detaches IPlugView before DestroyWindow */
		}
	}
#endif
	if (rec.hwnd != nullptr) {
		auto* ctx = reinterpret_cast<HxWinWindowCtx*> (GetWindowLongPtrW (rec.hwnd, GWLP_USERDATA));
		SetWindowLongPtrW (rec.hwnd, GWLP_USERDATA, 0);
		delete ctx;
		DestroyWindow (rec.hwnd);
		rec.hwnd = nullptr;
	}
}

static void
teardown_win_by_key_on_main (ARDOUR::PluginInsert* key, uint64_t only_gen = 0)
{
	std::unique_ptr<WinEditorRecord> rec;
	{
		std::lock_guard<std::mutex> lk (g_win_mu);
		auto it = g_win_editors.find (key);
		if (it != g_win_editors.end () && (only_gen == 0 || it->second->generation == only_gen)) {
			rec = std::move (it->second);
			g_win_editors.erase (it);
			stop_win_pump_locked ();
		}
	}
	if (rec) {
		teardown_win_record (*rec);
	}
}

struct HxWinDeferredClose {
	ARDOUR::PluginInsert* key;
	uint64_t              gen;
};

static gboolean
hx_win_deferred_close_cb (gpointer data)
{
	std::unique_ptr<HxWinDeferredClose> req (static_cast<HxWinDeferredClose*> (data));
	teardown_win_by_key_on_main (req->key, req->gen);
	return G_SOURCE_REMOVE;
}

static void
resize_hwnd_client (HWND hwnd, DWORD style, DWORD ex_style, int cw, int ch)
{
	RECT rc{ 0, 0, std::max (240, cw), std::max (140, ch) };
	AdjustWindowRectEx (&rc, style, FALSE, ex_style);
	const int ww = rc.right - rc.left;
	const int wh = rc.bottom - rc.top;
	SetWindowPos (hwnd, nullptr, 0, 0, ww, wh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK
hx_plugin_wnd_proc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	auto* ctx = reinterpret_cast<HxWinWindowCtx*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA));
	switch (msg) {
	case WM_CLOSE: {
		if (ctx) {
			ARDOUR::PluginInsert* key = ctx->key;
			uint64_t              gen = ctx->gen;
			{
				std::lock_guard<std::mutex> lk (g_win_mu);
				auto it = g_win_editors.find (key);
				if (it != g_win_editors.end () && it->second->generation == gen) {
					it->second->closing = true;
				}
			}
			ShowWindow (hwnd, SW_HIDE);
			g_idle_add (hx_win_deferred_close_cb, new HxWinDeferredClose{ key, gen });
			return 0;
		}
		break;
	}
	case WM_SIZING: {
#ifdef VST3_SUPPORT
		if (ctx && lParam != 0) {
			RECT* drag = reinterpret_cast<RECT*> (lParam);
			std::shared_ptr<ARDOUR::Plugin> plug;
			DWORD style = 0;
			DWORD ex_style = 0;
			bool  can_resize = false;
			{
				std::lock_guard<std::mutex> lk (g_win_mu);
				auto it = g_win_editors.find (ctx->key);
				if (it != g_win_editors.end () && it->second->generation == ctx->gen && !it->second->closing && it->second->is_vst3) {
					plug       = it->second->plugin;
					style      = it->second->style;
					ex_style   = it->second->ex_style;
					can_resize = it->second->resizable;
				}
			}
			if (can_resize) {
				if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plug)) {
					if (Steinberg::IPlugView* view = vst3->view ()) {
						RECT chrome{ 0, 0, 0, 0 };
						AdjustWindowRectEx (&chrome, style, FALSE, ex_style);
						const int extra_w = (chrome.right - chrome.left);
						const int extra_h = (chrome.bottom - chrome.top);
						const int req_cw  = std::max (240, static_cast<int> ((drag->right - drag->left) - extra_w));
						const int req_ch  = std::max (140, static_cast<int> ((drag->bottom - drag->top) - extra_h));
						Steinberg::ViewRect vr{ 0, 0, req_cw, req_ch };
						if (view->checkSizeConstraint (&vr) == Steinberg::kResultOk) {
							const int cw = std::max (240, static_cast<int> (vr.right - vr.left));
							const int ch = std::max (140, static_cast<int> (vr.bottom - vr.top));
							if (wParam == WMSZ_LEFT || wParam == WMSZ_TOPLEFT || wParam == WMSZ_BOTTOMLEFT) {
								drag->left = drag->right - (cw + extra_w);
							} else {
								drag->right = drag->left + (cw + extra_w);
							}
							if (wParam == WMSZ_TOP || wParam == WMSZ_TOPLEFT || wParam == WMSZ_TOPRIGHT) {
								drag->top = drag->bottom - (ch + extra_h);
							} else {
								drag->bottom = drag->top + (ch + extra_h);
							}
							return TRUE;
						}
					}
				}
			}
		}
#endif
		break;
	}
	case WM_SIZE: {
#ifdef VST3_SUPPORT
		if (ctx && wParam != SIZE_MINIMIZED) {
			const int cw = std::max (240, static_cast<int> (LOWORD (lParam)));
			const int ch = std::max (140, static_cast<int> (HIWORD (lParam)));
			std::shared_ptr<ARDOUR::Plugin> plug;
			{
				std::lock_guard<std::mutex> lk (g_win_mu);
				auto it = g_win_editors.find (ctx->key);
				if (it != g_win_editors.end () && it->second->generation == ctx->gen && !it->second->closing && it->second->is_vst3) {
					if (it->second->width == cw && it->second->height == ch) {
						return 0;
					}
					it->second->width  = cw;
					it->second->height = ch;
					plug               = it->second->plugin;
				}
			}
			if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plug)) {
				if (Steinberg::IPlugView* view = vst3->view ()) {
					Steinberg::ViewRect vr{ 0, 0, cw, ch };
					view->onSize (&vr);
				}
			}
		}
#endif
		break;
	}
	case WM_ENTERSIZEMOVE:
	case WM_ENTERMENULOOP:
		SetTimer (hwnd, kHxModalGlibTimerId, 10, nullptr);
		break;
	case WM_EXITSIZEMOVE:
	case WM_EXITMENULOOP:
		KillTimer (hwnd, kHxModalGlibTimerId);
		break;
	case WM_TIMER:
		if (wParam == kHxModalGlibTimerId) {
			hx_win_pump_glib_once ();
			return 0;
		}
		break;
	default:
		break;
	}
	return DefWindowProcW (hwnd, msg, wParam, lParam);
}

static bool
ensure_window_class ()
{
	if (g_win_class_registered) {
		return true;
	}
	WNDCLASSEXW wc;
	ZeroMemory (&wc, sizeof (wc));
	wc.cbSize        = sizeof (wc);
	wc.style         = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc   = hx_plugin_wnd_proc;
	wc.hInstance     = GetModuleHandleW (nullptr);
	wc.hCursor       = LoadCursorW (nullptr, MAKEINTRESOURCEW (32512)); /* IDC_ARROW as LPCWSTR */
	wc.hbrBackground = reinterpret_cast<HBRUSH> (COLOR_WINDOW + 1);
	wc.lpszClassName = kHxPluginWndClass;
	if (!RegisterClassExW (&wc)) {
		if (GetLastError () != ERROR_CLASS_ALREADY_EXISTS) {
			return false;
		}
	}
	g_win_class_registered = true;
	return true;
}

} // namespace

void
hx_plugin_editor_set_event_loop (PBD::EventLoop* loop)
{
	g_win_event_loop.store (loop, std::memory_order_release);
	DWORD expected = 0;
	g_win_main_tid.compare_exchange_strong (expected, GetCurrentThreadId (), std::memory_order_acq_rel);
}

bool
hx_plugin_editor_open (
    std::shared_ptr<ARDOUR::PluginInsert> insert,
    std::string const&                    title,
    HxPluginEditorState&                  out_state,
    std::string&                          error_out)
{
	if (!insert) {
		error_out = "Invalid plug-in insert";
		return false;
	}
	DWORD expected = 0;
	g_win_main_tid.compare_exchange_strong (expected, GetCurrentThreadId (), std::memory_order_acq_rel);
	if (g_win_main_tid.load (std::memory_order_acquire) != GetCurrentThreadId ()) {
		error_out = "the plug-in window could not be handled on the main thread";
		return false;
	}

	ARDOUR::PluginInsert*            key = insert.get ();
	std::unique_ptr<WinEditorRecord> stale_closing;
	HWND                             existing_hwnd = nullptr;
	{
		std::lock_guard<std::mutex> lk (g_win_mu);
		auto it = g_win_editors.find (key);
		if (it != g_win_editors.end () && it->second->closing) {
			stale_closing = std::move (it->second);
			g_win_editors.erase (it);
			stop_win_pump_locked ();
			it = g_win_editors.end ();
		}
		if (it != g_win_editors.end () && it->second->hwnd != nullptr) {
			existing_hwnd     = it->second->hwnd;
			it->second->title = title;
			out_state.open    = true;
			out_state.title   = it->second->title;
			out_state.width   = it->second->width;
			out_state.height  = it->second->height;
		}
	}
	if (existing_hwnd != nullptr) {
		std::wstring wtitle = utf8_to_wide (title);
		SetWindowTextW (existing_hwnd, wtitle.c_str ());
		ShowWindow (existing_hwnd, SW_SHOW);
		SetForegroundWindow (existing_hwnd);
		return true;
	}
	if (stale_closing) {
		teardown_win_record (*stale_closing);
		stale_closing.reset ();
	}

	std::shared_ptr<ARDOUR::Plugin> plugin = insert->plugin ();
	if (!plugin) {
		error_out = "this plug-in has no window; use its controls";
		return false;
	}

#ifdef VST3_SUPPORT
	auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plugin);
	if (!vst3) {
		error_out = "native Windows floating editors are currently supported for VST3 plug-ins";
		return false;
	}
	Steinberg::IPlugView* view = vst3->view ();
	if (!view || view->isPlatformTypeSupported (Steinberg::kPlatformTypeHWND) != Steinberg::kResultTrue) {
		if (view) {
			vst3->close_view ();
		}
		error_out = "this plug-in does not support a native Windows HWND view";
		return false;
	}
	if (!ensure_window_class ()) {
		vst3->close_view ();
		error_out = "could not register Win32 plug-in editor window class";
		return false;
	}

	int w = 640;
	int h = 420;
	Steinberg::ViewRect vrect{ 0, 0, 0, 0 };
	if (view->getSize (&vrect) == Steinberg::kResultOk) {
		w = std::max (240, static_cast<int> (vrect.right - vrect.left));
		h = std::max (140, static_cast<int> (vrect.bottom - vrect.top));
	}
	const bool resizable = (view->canResize () == Steinberg::kResultTrue);

	DWORD style    = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
	if (resizable) {
		style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
	}
	DWORD ex_style = WS_EX_TOPMOST | WS_EX_TOOLWINDOW;

	RECT rc{ 0, 0, w, h };
	AdjustWindowRectEx (&rc, style, FALSE, ex_style);
	const int ww = rc.right - rc.left;
	const int wh = rc.bottom - rc.top;

	std::wstring wtitle = utf8_to_wide (title);
	HWND hwnd = CreateWindowExW (
	    ex_style,
	    kHxPluginWndClass,
	    wtitle.c_str (),
	    style,
	    CW_USEDEFAULT,
	    CW_USEDEFAULT,
	    ww,
	    wh,
	    nullptr,
	    nullptr,
	    GetModuleHandleW (nullptr),
	    nullptr);
	if (!hwnd) {
		vst3->close_view ();
		error_out = "could not create Win32 plug-in editor window";
		return false;
	}

	if (view->attached (reinterpret_cast<void*> (hwnd), Steinberg::kPlatformTypeHWND) != Steinberg::kResultOk) {
		vst3->close_view ();
		DestroyWindow (hwnd);
		error_out = "VST3 plug-in failed to attach to HWND";
		return false;
	}

	Steinberg::ViewRect after_rect{ 0, 0, 0, 0 };
	if (view->getSize (&after_rect) == Steinberg::kResultOk) {
		int aw = std::max (240, static_cast<int> (after_rect.right - after_rect.left));
		int ah = std::max (140, static_cast<int> (after_rect.bottom - after_rect.top));
		if (aw != w || ah != h) {
			w = aw;
			h = ah;
			resize_hwnd_client (hwnd, style, ex_style, w, h);
		}
	}

	uint64_t gen = 0;
	{
		std::lock_guard<std::mutex> lk (g_win_mu);
		auto rec_ptr       = std::make_unique<WinEditorRecord> ();
		WinEditorRecord& r = *rec_ptr;
		gen                = g_win_next_gen++;
		r.generation       = gen;
		r.hwnd             = hwnd;
		r.title            = title;
		r.width            = w;
		r.height           = h;
		r.is_vst3          = true;
		r.resizable        = resizable;
		r.style            = style;
		r.ex_style         = ex_style;
		r.plugin           = plugin;

		SetWindowLongPtrW (hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (new HxWinWindowCtx{ key, gen }));

		vst3->OnResizeView.connect_same_thread (r.resize_conn, [key, gen] (int nw, int nh) {
			auto do_resize = [key, gen, nw, nh] () {
				const int cw = std::max (240, nw);
				const int ch = std::max (140, nh);
				HWND                            target = nullptr;
				DWORD                           st     = 0;
				DWORD                           ex_st  = 0;
				std::shared_ptr<ARDOUR::Plugin> plug;
				{
					std::lock_guard<std::mutex> lk2 (g_win_mu);
					auto it = g_win_editors.find (key);
					if (it != g_win_editors.end () && it->second->generation == gen && it->second->hwnd != nullptr && !it->second->closing) {
						target             = it->second->hwnd;
						st                 = it->second->style;
						ex_st              = it->second->ex_style;
						plug               = it->second->plugin;
						it->second->width  = cw;
						it->second->height = ch;
					}
				}
				if (target != nullptr) {
					resize_hwnd_client (target, st, ex_st, cw, ch);
					if (auto v3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plug)) {
						if (Steinberg::IPlugView* pv = v3->view ()) {
							Steinberg::ViewRect vr{ 0, 0, cw, ch };
							pv->onSize (&vr);
						}
					}
				}
			};
			if (GetCurrentThreadId () == g_win_main_tid.load (std::memory_order_acquire)) {
				do_resize ();
			} else if (PBD::EventLoop* loop = g_win_event_loop.load (std::memory_order_acquire)) {
				loop->call_slot (MISSING_INVALIDATOR, do_resize);
			}
		});

		insert->DropReferences.connect_same_thread (r.drop_conn, [key, gen] () {
			if (GetCurrentThreadId () == g_win_main_tid.load (std::memory_order_acquire)) {
				teardown_win_by_key_on_main (key, gen);
			} else if (PBD::EventLoop* loop = g_win_event_loop.load (std::memory_order_acquire)) {
				loop->call_slot (MISSING_INVALIDATOR, [key, gen] () { teardown_win_by_key_on_main (key, gen); });
			}
		});

		g_win_editors[key] = std::move (rec_ptr);
		ensure_win_pump_locked ();
	}

	ShowWindow (hwnd, SW_SHOW);
	UpdateWindow (hwnd);

	out_state.open   = true;
	out_state.title  = title;
	out_state.width  = w;
	out_state.height = h;
	return true;
#else
	error_out = "VST3 support is not enabled in this build";
	return false;
#endif
}

bool
hx_plugin_editor_close (std::shared_ptr<ARDOUR::PluginInsert> insert)
{
	if (!insert) {
		return false;
	}
	const DWORD main_tid = g_win_main_tid.load (std::memory_order_acquire);
	if (main_tid != 0 && main_tid != GetCurrentThreadId ()) {
		return false;
	}
	bool had = false;
	{
		std::lock_guard<std::mutex> lk (g_win_mu);
		had = (g_win_editors.find (insert.get ()) != g_win_editors.end ());
	}
	teardown_win_by_key_on_main (insert.get (), 0);
	return had;
}

HxPluginEditorState
hx_plugin_editor_state (std::shared_ptr<ARDOUR::PluginInsert> insert)
{
	HxPluginEditorState st;
	if (!insert) {
		return st;
	}
	std::lock_guard<std::mutex> lk (g_win_mu);
	auto it = g_win_editors.find (insert.get ());
	if (it != g_win_editors.end () && it->second->hwnd != nullptr && !it->second->closing) {
		st.open   = true;
		st.title  = it->second->title;
		st.width  = it->second->width;
		st.height = it->second->height;
	}
	return st;
}

void
hx_plugin_editor_close_all ()
{
	auto do_close_all = [] () {
		std::vector<std::unique_ptr<WinEditorRecord>> doomed;
		{
			std::lock_guard<std::mutex> lk (g_win_mu);
			for (auto& kv : g_win_editors) {
				doomed.push_back (std::move (kv.second));
			}
			g_win_editors.clear ();
			stop_win_pump_locked ();
		}
		for (auto& rec : doomed) {
			if (rec) {
				teardown_win_record (*rec);
			}
		}
	};

	const DWORD main_tid = g_win_main_tid.load (std::memory_order_acquire);
	if (main_tid == 0 || main_tid == GetCurrentThreadId ()) {
		do_close_all ();
	} else if (PBD::EventLoop* loop = g_win_event_loop.load (std::memory_order_acquire)) {
		struct Done {
			std::mutex              mu;
			std::condition_variable cv;
			bool                    done = false;
		};
		auto d = std::make_shared<Done> ();
		loop->call_slot (MISSING_INVALIDATOR, [d, do_close_all] () {
			do_close_all ();
			std::lock_guard<std::mutex> lk (d->mu);
			d->done = true;
			d->cv.notify_one ();
		});
		std::unique_lock<std::mutex> lk (d->mu);
		d->cv.wait_for (lk, std::chrono::seconds (5), [&d] () { return d->done; });
	}
}

#else /* !PLATFORM_WINDOWS && !_WIN32 */

void
hx_plugin_editor_set_event_loop (PBD::EventLoop*)
{
}

bool
hx_plugin_editor_open (
    std::shared_ptr<ARDOUR::PluginInsert>,
    std::string const&,
    HxPluginEditorState&,
    std::string& error_out)
{
	error_out = "Native Windows plug-in editor is only available on Windows";
	return false;
}

bool
hx_plugin_editor_close (std::shared_ptr<ARDOUR::PluginInsert>)
{
	return false;
}

HxPluginEditorState
hx_plugin_editor_state (std::shared_ptr<ARDOUR::PluginInsert>)
{
	return HxPluginEditorState ();
}

void
hx_plugin_editor_close_all ()
{
}

#endif
