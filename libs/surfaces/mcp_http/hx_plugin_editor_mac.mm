#include "hx_plugin_editor.h"

#ifdef __APPLE__

#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudioKit/CoreAudioKit.h>

#include <glib.h>

#include <algorithm>
#include <condition_variable>
#include <dlfcn.h>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "pbd/event_loop.h"
#include "pbd/signals.h"

#include "ardour/plugin.h"
#include "ardour/plugin_insert.h"

#ifdef AUDIOUNIT_SUPPORT
#include "ardour/audio_unit.h"
#include "CAAudioUnit.h"
#endif

#ifdef VST3_SUPPORT
#include "ardour/vst3_plugin.h"
#endif

namespace {

struct EditorRecord {
	NSPanel*                      panel           = nullptr;
	id                            close_observer  = nullptr;
	std::string                   title;
	int                           width           = 0;
	int                           height          = 0;
	bool                          is_vst3         = false;
	bool                          closing         = false; /* closed from its title bar, teardown queued */
	/* Strong: the plug-in must outlive its view. After an off-thread DropReferences the insert can be gone
	 * before the queued teardown runs; a weak_ptr would then skip VST3 close_view () (VST3PI::terminate
	 * asserts !_view) and leave an AU Cocoa view pointing at a destroyed AudioUnit. */
	std::shared_ptr<ARDOUR::Plugin> plugin;
	PBD::ScopedConnection         drop_conn;
	PBD::ScopedConnection         resize_conn;
};

static std::mutex                                    g_ed_mu;
static std::map<ARDOUR::PluginInsert*, EditorRecord> g_editors;
static PBD::EventLoop*                               g_event_loop = nullptr;
static guint                                         g_cocoa_pump_id = 0;

static void
stop_cocoa_pump_locked ()
{
	if (g_cocoa_pump_id != 0 && g_editors.empty ()) {
		g_source_remove (g_cocoa_pump_id);
		g_cocoa_pump_id = 0;
	}
}

/* GUI Studio: GDK's quartz event source already dequeues every NSEvent and hands the ones that are not
 * its own to [NSApp sendEvent:]. Draining the queue here would steal GTK's events. [NSApp isRunning] is
 * false there too (GDK never calls -run), so check for an open GDK display instead. */
static bool
hx_gdk_is_pumping ()
{
	typedef void* (*get_display_fn) (void);
	static get_display_fn fn = (get_display_fn)dlsym (RTLD_DEFAULT, "gdk_display_get_default");
	return fn != nullptr && fn () != nullptr;
}

static gboolean
hx_cocoa_pump_cb (gpointer)
{
	if (NSApp == nullptr || [NSApp isRunning] || hx_gdk_is_pumping ()) {
		return G_SOURCE_CONTINUE;
	}
	@autoreleasepool {
		while (NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
		                                        untilDate:nullptr
		                                           inMode:NSDefaultRunLoopMode
		                                          dequeue:YES]) {
			[NSApp sendEvent:ev];
		}
		[NSApp updateWindows];
		CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0, true);
	}
	return G_SOURCE_CONTINUE;
}

static void
ensure_cocoa_pump_locked ()
{
	if (g_cocoa_pump_id == 0 && !g_editors.empty ()) {
		g_cocoa_pump_id = g_timeout_add (16, hx_cocoa_pump_cb, nullptr);
	}
}

static void
ensure_nsapp ()
{
	if (NSApp == nullptr) {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
	}
}

static void
teardown_record (EditorRecord& rec)
{
	rec.drop_conn.disconnect ();
	rec.resize_conn.disconnect ();
	if (rec.close_observer != nullptr) {
		[[NSNotificationCenter defaultCenter] removeObserver:rec.close_observer];
		rec.close_observer = nullptr;
	}
#ifdef VST3_SUPPORT
	if (rec.is_vst3) {
		if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (rec.plugin)) {
			vst3->close_view (); /* calls IPlugView::removed () itself */
		}
	}
#endif
	if (rec.panel != nullptr) {
		[rec.panel orderOut:nullptr];
		[rec.panel setContentView:nullptr];
		[rec.panel close];
		[rec.panel release];
		rec.panel = nullptr;
	}
}

/* only_panel: when set, tear down only if the record still holds that panel (a queued title-bar close
 * must not close a window opened again since). The plug-in is released after the lock is dropped. */
static void
teardown_by_key_on_main (ARDOUR::PluginInsert* key, NSPanel* only_panel = nullptr)
{
	std::shared_ptr<ARDOUR::Plugin> keep;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (key);
		if (it != g_editors.end () && (only_panel == nullptr || it->second.panel == only_panel)) {
			@autoreleasepool {
				teardown_record (it->second);
			}
			keep = std::move (it->second.plugin);
			g_editors.erase (it);
			stop_cocoa_pump_locked ();
		}
	}
}

struct HxDeferredClose {
	ARDOUR::PluginInsert* key;
	NSPanel*              panel; /* identity only, never messaged */
};

static gboolean
hx_deferred_close_cb (gpointer data)
{
	std::unique_ptr<HxDeferredClose> req (static_cast<HxDeferredClose*> (data));
	teardown_by_key_on_main (req->key, req->panel);
	return G_SOURCE_REMOVE;
}

#ifdef AUDIOUNIT_SUPPORT
static NSView*
create_au_cocoa_view (AudioUnit au)
{
	UInt32   dataSize   = 0;
	Boolean  isWritable = false;
	OSStatus err        = AudioUnitGetPropertyInfo (au, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &dataSize, &isWritable);
	if (err == noErr && dataSize >= sizeof (AudioUnitCocoaViewInfo)) {
		AudioUnitCocoaViewInfo* info = (AudioUnitCocoaViewInfo*)malloc (dataSize);
		if (info) {
			err = AudioUnitGetProperty (au, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, info, &dataSize);
			NSView* view = nullptr;
			if (err == noErr && info->mCocoaAUViewBundleLocation != NULL) {
				NSURL*    bundleURL = (__bridge NSURL*)info->mCocoaAUViewBundleLocation;
				NSBundle* bundle    = [NSBundle bundleWithURL:bundleURL];
				if (bundle) {
					NSString* clsName = (__bridge NSString*)info->mCocoaAUViewClass[0];
					Class     cls     = [bundle classNamed:clsName];
					if (cls && [cls conformsToProtocol:@protocol (AUCocoaUIBase)]) {
						id<AUCocoaUIBase> factory = [[cls alloc] init];
						if (factory) {
							view = [[factory uiViewForAudioUnit:au withSize:NSMakeSize (600, 400)] retain];
							[(NSObject*)factory release];
						}
					}
				}
				CFRelease (info->mCocoaAUViewBundleLocation);
				UInt32 nClasses = (dataSize - sizeof (CFURLRef)) / sizeof (CFStringRef);
				for (UInt32 i = 0; i < nClasses; ++i) {
					if (info->mCocoaAUViewClass[i] != NULL) {
						CFRelease (info->mCocoaAUViewClass[i]);
					}
				}
			}
			free (info);
			if (view) {
				return view;
			}
		}
	}

	/* Fallback to Apple's AUGenericView for AUs without a custom Cocoa UI */
	AUGenericView* generic = [[AUGenericView alloc] initWithAudioUnit:au];
	if (generic) {
		[generic setShowsExpertParameters:YES];
		return generic;
	}
	return nullptr;
}
#endif

} // namespace

void
hx_plugin_editor_set_event_loop (PBD::EventLoop* loop)
{
	g_event_loop = loop;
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
	if (![NSThread isMainThread]) {
		error_out = "the plug-in window could not be handled on the main thread";
		return false;
	}

	ARDOUR::PluginInsert* key = insert.get ();
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (key);
		if (it != g_editors.end () && it->second.closing) {
			/* closed from its title bar, teardown still queued: finish it now and open a new window */
			std::shared_ptr<ARDOUR::Plugin> keep = std::move (it->second.plugin);
			@autoreleasepool {
				teardown_record (it->second);
			}
			g_editors.erase (it);
			it = g_editors.end ();
		}
		if (it != g_editors.end () && it->second.panel != nullptr) {
			@autoreleasepool {
				[it->second.panel setTitle:[NSString stringWithUTF8String:title.c_str ()]];
				[it->second.panel orderFrontRegardless];
			}
			it->second.title = title;
			out_state.open   = true;
			out_state.title  = it->second.title;
			out_state.width  = it->second.width;
			out_state.height = it->second.height;
			return true;
		}
	}

	std::shared_ptr<ARDOUR::Plugin> plugin = insert->plugin ();
	if (!plugin) {
		error_out = "this plug-in has no window; use its controls";
		return false;
	}

	@autoreleasepool {
		ensure_nsapp ();

		NSView* host_view = nullptr;
		int     w         = 0;
		int     h         = 0;
		bool    is_vst3   = false;

#ifdef AUDIOUNIT_SUPPORT
		if (auto au_plug = std::dynamic_pointer_cast<ARDOUR::AUPlugin> (plugin)) {
			auto ca_au = au_plug->get_au ();
			if (ca_au && ca_au->AU ()) {
				host_view = create_au_cocoa_view (ca_au->AU ());
				if (host_view) {
					NSRect f = [host_view frame];
					w        = std::max (240, (int)f.size.width);
					h        = std::max (140, (int)f.size.height);
				}
			}
		}
#endif

#ifdef VST3_SUPPORT
		std::shared_ptr<ARDOUR::VST3Plugin> vst3_plug;
		if (!host_view) {
			if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plugin)) {
				Steinberg::IPlugView* view = vst3->view ();
				if (view && view->isPlatformTypeSupported (Steinberg::kPlatformTypeNSView) == Steinberg::kResultTrue) {
					Steinberg::ViewRect rect;
					if (view->getSize (&rect) == Steinberg::kResultOk) {
						w = std::max (240, (int)(rect.right - rect.left));
						h = std::max (140, (int)(rect.bottom - rect.top));
					} else {
						w = 640;
						h = 420;
					}
					host_view = [[NSView alloc] initWithFrame:NSMakeRect (0, 0, w, h)];
					if (view->attached ((__bridge void*)host_view, Steinberg::kPlatformTypeNSView) != Steinberg::kResultOk) {
						/* VST3PI owns this view (_view): a bare view->release () here left VST3PI with a dangling
						 * pointer that the next view () or terminate () would use. close_view () releases it and
						 * clears _view; its removed () on a view that never attached is a no-op for plug-ins. */
						vst3->close_view ();
						[host_view release];
						host_view = nullptr;
					} else {
						is_vst3   = true;
						vst3_plug = vst3;
					}
				}
			}
		}
#endif

		if (!host_view) {
			error_out = "this plug-in has no window; use its controls";
			return false;
		}

		NSRect            rect  = NSMakeRect (120, 120, w, h);
		NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow;
		NSPanel*          panel = [[NSPanel alloc] initWithContentRect:rect
		                                                     styleMask:style
		                                                       backing:NSBackingStoreBuffered
		                                                         defer:NO];
		[panel setTitle:[NSString stringWithUTF8String:title.c_str ()]];
		[panel setFloatingPanel:YES];
		/* The headless engine is an accessory app that is never active: an NSPanel hides itself while its
		 * app is inactive (hidesOnDeactivate defaults to YES), so the window was created but never on screen.
		 * Under GDK (GUI Studio) the app is a regular, active app and keeps the usual panel behaviour. */
		if (!hx_gdk_is_pumping ()) {
			[panel setHidesOnDeactivate:NO];
		}
		[panel setReleasedWhenClosed:NO];
		[panel setContentView:host_view];
		[host_view release];
		[panel orderFrontRegardless];

		std::lock_guard<std::mutex> lk (g_ed_mu);
		EditorRecord&               rec = g_editors[key];
		rec.panel                       = panel;
		rec.title                       = title;
		rec.width                       = w;
		rec.height                      = h;
		rec.is_vst3                     = is_vst3;
		rec.plugin                      = plugin;

		rec.close_observer = [[NSNotificationCenter defaultCenter]
		    addObserverForName:NSWindowWillCloseNotification
		                object:panel
		                 queue:nullptr
		            usingBlock:^ (NSNotification*) {
			            /* Title-bar close: we are inside -[NSWindow close]. Releasing the panel here would free
			             * it under AppKit's feet, so mark the record closed now and tear down from the main loop. */
			            {
				            std::lock_guard<std::mutex> lk2 (g_ed_mu);
				            auto                        it2 = g_editors.find (key);
				            if (it2 != g_editors.end () && it2->second.panel == panel) {
					            it2->second.closing = true;
				            }
			            }
			            g_idle_add (hx_deferred_close_cb, new HxDeferredClose{ key, panel });
		            }];

#ifdef VST3_SUPPORT
		if (vst3_plug) {
			vst3_plug->OnResizeView.connect_same_thread (rec.resize_conn, [key] (int nw, int nh) {
				auto do_resize = [key, nw, nh] () {
					const int cw    = std::max (240, nw);
					const int ch    = std::max (140, nh);
					NSPanel*  panel = nullptr;
					{
						std::lock_guard<std::mutex> lk2 (g_ed_mu);
						auto                        it = g_editors.find (key);
						if (it != g_editors.end () && it->second.panel != nullptr && !it->second.closing) {
							panel             = it->second.panel;
							it->second.width  = cw;
							it->second.height = ch;
						}
					}
					/* Outside the lock: a plug-in may answer the frame change by asking to resize again from
					 * inside setContentSize. Teardown also runs on this (main) thread, so the panel stays valid. */
					if (panel != nullptr) {
						@autoreleasepool {
							[panel setContentSize:NSMakeSize (cw, ch)];
						}
					}
				};
				if ([NSThread isMainThread]) {
					do_resize ();
				} else if (g_event_loop) {
					g_event_loop->call_slot (MISSING_INVALIDATOR, do_resize);
				}
			});
		}
#endif

		insert->DropReferences.connect_same_thread (rec.drop_conn, [key] () {
			if ([NSThread isMainThread]) {
				teardown_by_key_on_main (key);
			} else if (g_event_loop) {
				g_event_loop->call_slot (MISSING_INVALIDATOR, [key] () { teardown_by_key_on_main (key); });
			}
		});

		ensure_cocoa_pump_locked ();

		out_state.open   = true;
		out_state.title  = title;
		out_state.width  = w;
		out_state.height = h;
		return true;
	}
}

bool
hx_plugin_editor_close (std::shared_ptr<ARDOUR::PluginInsert> insert)
{
	if (!insert || ![NSThread isMainThread]) {
		return false;
	}
	std::shared_ptr<ARDOUR::Plugin> keep; /* released after the lock */
	std::lock_guard<std::mutex>     lk (g_ed_mu);
	auto                            it = g_editors.find (insert.get ());
	if (it == g_editors.end ()) {
		return false;
	}
	const bool was_open = !it->second.closing;
	@autoreleasepool {
		teardown_record (it->second);
	}
	keep = std::move (it->second.plugin);
	g_editors.erase (it);
	stop_cocoa_pump_locked ();
	return was_open;
}

HxPluginEditorState
hx_plugin_editor_state (std::shared_ptr<ARDOUR::PluginInsert> insert)
{
	HxPluginEditorState st;
	if (!insert) {
		return st;
	}
	std::lock_guard<std::mutex> lk (g_ed_mu);
	auto                        it = g_editors.find (insert.get ());
	if (it == g_editors.end () || it->second.panel == nullptr || it->second.closing) {
		return st;
	}
	st.open   = true;
	st.title  = it->second.title;
	st.width  = it->second.width;
	st.height = it->second.height;
	return st;
}

void
hx_plugin_editor_close_all ()
{
	auto do_close_all = [] () {
		std::vector<std::shared_ptr<ARDOUR::Plugin>> keep; /* released after the lock */
		std::lock_guard<std::mutex>                  lk (g_ed_mu);
		@autoreleasepool {
			for (auto& kv : g_editors) {
				teardown_record (kv.second);
				keep.push_back (std::move (kv.second.plugin));
			}
		}
		g_editors.clear ();
		stop_cocoa_pump_locked ();
	};

	if ([NSThread isMainThread]) {
		do_close_all ();
	} else if (g_event_loop) {
		/* Shared, not on this stack: after the 5 s timeout the queued slot may still run later. */
		struct Done {
			std::mutex              mu;
			std::condition_variable cv;
			bool                    done = false;
		};
		auto d = std::make_shared<Done> ();
		g_event_loop->call_slot (MISSING_INVALIDATOR, [d, do_close_all] () {
			do_close_all ();
			std::lock_guard<std::mutex> lk (d->mu);
			d->done = true;
			d->cv.notify_one ();
		});
		std::unique_lock<std::mutex> lk (d->mu);
		d->cv.wait_for (lk, std::chrono::seconds (5), [&d] () { return d->done; });
	}
}

#endif
