#include "hx_plugin_editor.h"

#ifdef __APPLE__

#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudioKit/CoreAudioKit.h>

#include <glib.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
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

#ifdef VST3_SUPPORT
@interface HxVst3WindowDelegate : NSObject <NSWindowDelegate> {
@public
	ARDOUR::PluginInsert* _key;
	uint64_t              _gen;
}
- (instancetype)initWithKey:(ARDOUR::PluginInsert*)key generation:(uint64_t)gen;
@end
#endif

namespace {

struct EditorRecord {
	NSPanel*                      panel           = nullptr;
	id                            close_observer  = nullptr;
#ifdef VST3_SUPPORT
	HxVst3WindowDelegate*         window_delegate = nullptr;
#endif
	uint64_t                      generation      = 0;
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

static std::mutex                                                     g_ed_mu;
static std::map<ARDOUR::PluginInsert*, std::unique_ptr<EditorRecord>> g_editors;
static uint64_t                                                       g_next_gen = 1;
static std::atomic<PBD::EventLoop*>                                   g_event_loop{ nullptr };
static guint                                                          g_cocoa_pump_id = 0;
static CFRunLoopTimerRef                                              g_modal_glib_timer = nullptr;
static bool                                                           g_nsapp_launched = false;
static bool                                                           g_in_glib_modal_pump = false;

static NSString*
ns_title (std::string const& s)
{
	NSString* t = [NSString stringWithUTF8String:s.c_str ()];
	return t ? t : @"";
}

/* Runs in kCFRunLoopCommonModes (including AppKit event-tracking and modal panel loops)
 * so dragging/resizing a plug-in window, opening a popup menu, or a plug-in's runModal
 * never freezes GLib / MCP calls from the DAW web UI. */
static void
hx_modal_glib_timer_cb (CFRunLoopTimerRef, void*)
{
	if (g_in_glib_modal_pump) {
		return;
	}
	g_in_glib_modal_pump = true;
	GMainContext* ctx = g_main_context_default ();
	if (ctx && g_main_context_acquire (ctx)) {
		for (int i = 0; i < 16 && g_main_context_iteration (ctx, FALSE); ++i) { }
		g_main_context_release (ctx);
	}
	g_in_glib_modal_pump = false;
}

static void
ensure_modal_glib_timer ()
{
	if (g_modal_glib_timer == nullptr) {
		g_modal_glib_timer = CFRunLoopTimerCreate (
		    kCFAllocatorDefault,
		    CFAbsoluteTimeGetCurrent () + 0.01,
		    0.010, /* 10 ms */
		    0,
		    0,
		    hx_modal_glib_timer_cb,
		    nullptr);
		if (g_modal_glib_timer != nullptr) {
			CFRunLoopAddTimer (CFRunLoopGetMain (), g_modal_glib_timer, kCFRunLoopCommonModes);
		}
	}
}

static gboolean hx_cocoa_pump_cb (gpointer);

static void
stop_cocoa_pump_locked ()
{
	/* Once NSApp has launched and connected to WindowServer, relax the pump to 100 ms
	 * when no editors are open (so WindowServer never marks hypnomix-engine "Not Responding"
	 * without burning 125 wakeups/sec on battery). */
	if (g_editors.empty () && g_cocoa_pump_id != 0) {
		g_source_remove (g_cocoa_pump_id);
		g_cocoa_pump_id = g_nsapp_launched ? g_timeout_add (100, hx_cocoa_pump_cb, nullptr) : 0;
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
	if (NSApp == nullptr || [NSApp isRunning] || hx_gdk_is_pumping () || g_in_glib_modal_pump) {
		return G_SOURCE_CONTINUE;
	}
	@autoreleasepool {
		/* Drain pending AppKit events (bounded per tick so mouse-move floods cannot starve GLib/MCP). */
		for (int i = 0; i < 64; ++i) {
			NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
			                                 untilDate:nullptr
			                                    inMode:NSDefaultRunLoopMode
			                                   dequeue:YES];
			if (ev == nullptr) {
				break;
			}
			[NSApp sendEvent:ev];
		}
		[NSApp updateWindows];
		/* Drain ready CFRunLoop sources/timers/Mach ports within a 4 ms budget so WKWebView
		 * plug-ins (HypnoVocal/HypnoRack) stay fluid without starving GLib/MCP. */
		const CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent () + 0.004;
		for (int i = 0; i < 64; ++i) {
			CFRunLoopRunResult res = CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.0, true);
			if (res != kCFRunLoopRunHandledSource || CFAbsoluteTimeGetCurrent () >= deadline) {
				break;
			}
		}
	}
	return G_SOURCE_CONTINUE;
}

static void
ensure_cocoa_pump_locked ()
{
	if (!g_editors.empty ()) {
		if (g_cocoa_pump_id != 0) {
			g_source_remove (g_cocoa_pump_id);
		}
		g_cocoa_pump_id = g_timeout_add (8, hx_cocoa_pump_cb, nullptr);
	}
}

static void
ensure_nsapp ()
{
	if (NSApp == nullptr) {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
	}
	if (!g_nsapp_launched && ![NSApp isRunning] && !hx_gdk_is_pumping ()) {
		g_nsapp_launched = true;
		[NSApp finishLaunching];
		ensure_modal_glib_timer ();
	}
}

/* Always invoked on the main thread and OUTSIDE g_ed_mu so AppKit / plug-in view callbacks
 * (IPlugView::removed, NSWindow notifications/delegates) can never deadlock re-entering g_ed_mu. */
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
	if (rec.panel != nullptr && rec.window_delegate != nullptr) {
		[rec.panel setDelegate:nullptr];
	}
	if (rec.window_delegate != nullptr) {
		[rec.window_delegate release];
		rec.window_delegate = nullptr;
	}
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

/* only_gen: when non-zero, tear down only if the record still carries that generation
 * (prevents ABA pointer reuse and stops a queued title-bar close from closing a reopened window). */
static void
teardown_by_key_on_main (ARDOUR::PluginInsert* key, uint64_t only_gen = 0)
{
	std::unique_ptr<EditorRecord> rec;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (key);
		if (it != g_editors.end () && (only_gen == 0 || it->second->generation == only_gen)) {
			rec = std::move (it->second);
			g_editors.erase (it);
			stop_cocoa_pump_locked ();
		}
	}
	if (rec) {
		@autoreleasepool {
			teardown_record (*rec);
		}
	}
}

struct HxDeferredClose {
	ARDOUR::PluginInsert* key;
	uint64_t              generation;
};

static gboolean
hx_deferred_close_cb (gpointer data)
{
	std::unique_ptr<HxDeferredClose> req (static_cast<HxDeferredClose*> (data));
	teardown_by_key_on_main (req->key, req->generation);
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
				if (bundle && dataSize >= sizeof (CFURLRef) + sizeof (CFStringRef) && info->mCocoaAUViewClass[0] != NULL) {
					[bundle load];
					NSString* clsName = (__bridge NSString*)info->mCocoaAUViewClass[0];
					Class     cls     = [bundle classNamed:clsName];
					if (cls && ([cls conformsToProtocol:@protocol (AUCocoaUIBase)]
					            || [cls instancesRespondToSelector:@selector (uiViewForAudioUnit:withSize:)])) {
						id<AUCocoaUIBase> factory = [[cls alloc] init];
						if (factory) {
							view = [[factory uiViewForAudioUnit:au withSize:NSMakeSize (800, 520)] retain];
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

#ifdef VST3_SUPPORT
@implementation HxVst3WindowDelegate

- (instancetype)initWithKey:(ARDOUR::PluginInsert*)key generation:(uint64_t)gen
{
	if ((self = [super init])) {
		_key = key;
		_gen = gen;
	}
	return self;
}

- (NSSize)windowWillResize:(NSWindow*)sender toSize:(NSSize)frameSize
{
	std::shared_ptr<ARDOUR::Plugin> plug;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (_key);
		if (it != g_editors.end () && it->second->generation == _gen && !it->second->closing && it->second->is_vst3) {
			plug = it->second->plugin;
		}
	}
	if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plug)) {
		Steinberg::IPlugView* view = vst3->view ();
		if (view) {
			NSRect              cr = [sender contentRectForFrameRect:NSMakeRect (0, 0, frameSize.width, frameSize.height)];
			Steinberg::ViewRect vr{ 0, 0, std::max (240, (int)cr.size.width), std::max (140, (int)cr.size.height) };
			if (view->checkSizeConstraint (&vr) == Steinberg::kResultOk) {
				int    cw = std::max (240, (int)(vr.right - vr.left));
				int    ch = std::max (140, (int)(vr.bottom - vr.top));
				NSRect fr = [sender frameRectForContentRect:NSMakeRect (0, 0, cw, ch)];
				return fr.size;
			}
		}
	}
	return frameSize;
}

- (void)windowDidResize:(NSNotification*)note
{
	NSWindow* sender = [note object];
	if (!sender || ![sender contentView]) {
		return;
	}
	NSSize cs = [[sender contentView] bounds].size;
	int    cw = std::max (240, (int)cs.width);
	int    ch = std::max (140, (int)cs.height);

	std::shared_ptr<ARDOUR::Plugin> plug;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (_key);
		if (it != g_editors.end () && it->second->generation == _gen && !it->second->closing && it->second->is_vst3) {
			if (it->second->width == cw && it->second->height == ch) {
				return;
			}
			it->second->width  = cw;
			it->second->height = ch;
			plug               = it->second->plugin;
		}
	}
	if (auto vst3 = std::dynamic_pointer_cast<ARDOUR::VST3Plugin> (plug)) {
		Steinberg::IPlugView* view = vst3->view ();
		if (view) {
			Steinberg::ViewRect vr{ 0, 0, cw, ch };
			view->onSize (&vr);
		}
	}
}

@end
#endif

void
hx_plugin_editor_set_event_loop (PBD::EventLoop* loop)
{
	g_event_loop.store (loop, std::memory_order_release);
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

	ARDOUR::PluginInsert*         key            = insert.get ();
	std::unique_ptr<EditorRecord> stale_closing;
	NSPanel*                      existing_panel = nullptr;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (key);
		if (it != g_editors.end () && it->second->closing) {
			/* closed from its title bar, teardown still queued: detach now, tear down outside the lock */
			stale_closing = std::move (it->second);
			g_editors.erase (it);
			stop_cocoa_pump_locked ();
			it = g_editors.end ();
		}
		if (it != g_editors.end () && it->second->panel != nullptr) {
			existing_panel   = it->second->panel;
			it->second->title = title;
			out_state.open   = true;
			out_state.title  = it->second->title;
			out_state.width  = it->second->width;
			out_state.height = it->second->height;
		}
	}
	if (existing_panel != nullptr) {
		/* Outside g_ed_mu (safe: teardown also runs on this same main thread). */
		@autoreleasepool {
			[existing_panel setTitle:ns_title (title)];
			if (!hx_gdk_is_pumping ()) {
				[NSApp activateIgnoringOtherApps:YES];
				[existing_panel makeKeyAndOrderFront:nullptr];
			}
			[existing_panel orderFrontRegardless];
		}
		return true;
	}
	if (stale_closing) {
		@autoreleasepool {
			teardown_record (*stale_closing);
		}
		stale_closing.reset ();
	}

	std::shared_ptr<ARDOUR::Plugin> plugin = insert->plugin ();
	if (!plugin) {
		error_out = "this plug-in has no window; use its controls";
		return false;
	}

	@autoreleasepool {
		ensure_nsapp ();

		NSView*  host_view  = nullptr;
		NSPanel* panel      = nullptr;
		int      w          = 0;
		int      h          = 0;
		bool     is_vst3    = false;
		bool     resizable  = false;

		auto make_panel = [&] (int pw, int ph, bool can_resize) -> NSPanel* {
			NSRect            rect  = NSMakeRect (120, 120, pw, ph);
			NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow;
			if (can_resize) {
				style |= NSWindowStyleMaskResizable;
			}
			NSPanel* p = [[NSPanel alloc] initWithContentRect:rect
			                                        styleMask:style
			                                          backing:NSBackingStoreBuffered
			                                            defer:NO];
			[p setTitle:ns_title (title)];
			[p setFloatingPanel:YES];
			/* The headless engine is an accessory app in a separate process from Hypnomix.app:
			 * keep the plug-in panel above Hypnomix.app (including fullscreen Spaces) and never auto-hide. */
			if (!hx_gdk_is_pumping ()) {
				[p setHidesOnDeactivate:NO];
				[p setLevel:NSFloatingWindowLevel];
				[p setCollectionBehavior:NSWindowCollectionBehaviorMoveToActiveSpace | NSWindowCollectionBehaviorFullScreenAuxiliary];
			}
			[p setReleasedWhenClosed:NO];
			[p center];
			return p;
		};

#ifdef AUDIOUNIT_SUPPORT
		if (auto au_plug = std::dynamic_pointer_cast<ARDOUR::AUPlugin> (plugin)) {
			auto ca_au = au_plug->get_au ();
			if (ca_au && ca_au->AU ()) {
				host_view = create_au_cocoa_view (ca_au->AU ());
				if (host_view) {
					NSRect f  = [host_view frame];
					w         = (f.size.width >= 100) ? (int)f.size.width : 800;
					h         = (f.size.height >= 80) ? (int)f.size.height : 520;
					resizable = true;
					panel     = make_panel (w, h, resizable);
					[panel setContentView:host_view];
					[host_view release];
				}
			}
		}
#endif

#ifdef VST3_SUPPORT
		std::shared_ptr<ARDOUR::VST3Plugin> vst3_plug;
		if (!panel) {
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
					resizable = (view->canResize () == Steinberg::kResultTrue);
					/* Create the NSPanel and attach host_view to it BEFORE calling IPlugView::attached():
					 * Metal/OpenGL VST3 plug-ins dereference [parentNSView window] inside attached()
					 * and SIGSEGV if host_view is windowless. */
					panel     = make_panel (w, h, resizable);
					host_view = [[NSView alloc] initWithFrame:NSMakeRect (0, 0, w, h)];
					[host_view setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
					[panel setContentView:host_view];
					[host_view release];
					if (view->attached ((__bridge void*)host_view, Steinberg::kPlatformTypeNSView) != Steinberg::kResultOk) {
						/* VST3PI owns this view (_view): close_view () releases it and clears _view. */
						vst3->close_view ();
						[panel orderOut:nullptr];
						[panel setContentView:nullptr];
						[panel close];
						[panel release];
						panel = nullptr;
					} else {
						is_vst3   = true;
						vst3_plug = vst3;
						Steinberg::ViewRect after_rect;
						if (view->getSize (&after_rect) == Steinberg::kResultOk) {
							int aw = std::max (240, (int)(after_rect.right - after_rect.left));
							int ah = std::max (140, (int)(after_rect.bottom - after_rect.top));
							if (aw != w || ah != h) {
								w = aw;
								h = ah;
								[panel setContentSize:NSMakeSize (w, h)];
							}
						}
					}
				} else if (view) {
					vst3->close_view ();
				}
			}
		}
#endif

		if (!panel) {
			error_out = "this plug-in has no window; use its controls";
			return false;
		}

		uint64_t gen = 0;
		{
			std::lock_guard<std::mutex>   lk (g_ed_mu);
			auto                          rec_ptr = std::make_unique<EditorRecord> ();
			EditorRecord&                 rec     = *rec_ptr;
			gen                                   = g_next_gen++;
			rec.generation                        = gen;
			rec.panel                             = panel;
			rec.title                             = title;
			rec.width                             = w;
			rec.height                            = h;
			rec.is_vst3                           = is_vst3;
			rec.plugin                            = plugin;

#ifdef VST3_SUPPORT
			if (is_vst3 && resizable) {
				rec.window_delegate = [[HxVst3WindowDelegate alloc] initWithKey:key generation:gen];
				[panel setDelegate:rec.window_delegate];
			}
#endif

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
					            if (it2 != g_editors.end () && it2->second->generation == gen) {
						            it2->second->closing = true;
					            }
				            }
				            g_idle_add (hx_deferred_close_cb, new HxDeferredClose{ key, gen });
			            }];

#ifdef VST3_SUPPORT
			if (vst3_plug) {
				vst3_plug->OnResizeView.connect_same_thread (rec.resize_conn, [key, gen] (int nw, int nh) {
					auto do_resize = [key, gen, nw, nh] () {
						const int cw    = std::max (240, nw);
						const int ch    = std::max (140, nh);
						NSPanel*  panel = nullptr;
						{
							std::lock_guard<std::mutex> lk2 (g_ed_mu);
							auto                        it = g_editors.find (key);
							if (it != g_editors.end () && it->second->generation == gen && it->second->panel != nullptr && !it->second->closing) {
								panel              = it->second->panel;
								it->second->width  = cw;
								it->second->height = ch;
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
					} else if (PBD::EventLoop* loop = g_event_loop.load (std::memory_order_acquire)) {
						loop->call_slot (MISSING_INVALIDATOR, do_resize);
					}
				});
			}
#endif

			insert->DropReferences.connect_same_thread (rec.drop_conn, [key, gen] () {
				if ([NSThread isMainThread]) {
					teardown_by_key_on_main (key, gen);
				} else if (PBD::EventLoop* loop = g_event_loop.load (std::memory_order_acquire)) {
					loop->call_slot (MISSING_INVALIDATOR, [key, gen] () { teardown_by_key_on_main (key, gen); });
				}
			});

			g_editors[key] = std::move (rec_ptr);
			ensure_cocoa_pump_locked ();
		}

		if (!hx_gdk_is_pumping ()) {
			[NSApp activateIgnoringOtherApps:YES];
			[panel makeKeyAndOrderFront:nullptr];
		}
		[panel orderFrontRegardless];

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
	std::unique_ptr<EditorRecord> rec;
	bool                          was_open = false;
	{
		std::lock_guard<std::mutex> lk (g_ed_mu);
		auto                        it = g_editors.find (insert.get ());
		if (it == g_editors.end ()) {
			return false;
		}
		was_open = !it->second->closing;
		rec      = std::move (it->second);
		g_editors.erase (it);
		stop_cocoa_pump_locked ();
	}
	if (rec) {
		@autoreleasepool {
			teardown_record (*rec);
		}
	}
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
	if (it == g_editors.end () || it->second->panel == nullptr || it->second->closing) {
		return st;
	}
	st.open   = true;
	st.title  = it->second->title;
	st.width  = it->second->width;
	st.height = it->second->height;
	return st;
}

void
hx_plugin_editor_close_all ()
{
	auto do_close_all = [] () {
		std::vector<std::unique_ptr<EditorRecord>> recs;
		{
			std::lock_guard<std::mutex> lk (g_ed_mu);
			recs.reserve (g_editors.size ());
			for (auto& kv : g_editors) {
				recs.push_back (std::move (kv.second));
			}
			g_editors.clear ();
			stop_cocoa_pump_locked ();
		}
		@autoreleasepool {
			for (auto& rec : recs) {
				if (rec) {
					teardown_record (*rec);
				}
			}
		}
	};

	if ([NSThread isMainThread]) {
		do_close_all ();
	} else if (PBD::EventLoop* loop = g_event_loop.load (std::memory_order_acquire)) {
		/* Shared, not on this stack: after the 5 s timeout the queued slot may still run later. */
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

#endif
