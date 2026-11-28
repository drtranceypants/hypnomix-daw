#pragma once

#include <memory>
#include <string>

namespace ARDOUR {
class PluginInsert;
}

struct HxPluginEditorState {
	bool        open   = false;
	std::string title;
	int         width  = 0;
	int         height = 0;
};

/* Must be called on the main/UI thread (via PBD::EventLoop::call_slot). */
bool hx_plugin_editor_open (
    std::shared_ptr<ARDOUR::PluginInsert> insert,
    std::string const&                    title,
    HxPluginEditorState&                  out_state,
    std::string&                          error_out);

bool                hx_plugin_editor_close (std::shared_ptr<ARDOUR::PluginInsert> insert);
HxPluginEditorState hx_plugin_editor_state (std::shared_ptr<ARDOUR::PluginInsert> insert);
void                hx_plugin_editor_close_all ();
