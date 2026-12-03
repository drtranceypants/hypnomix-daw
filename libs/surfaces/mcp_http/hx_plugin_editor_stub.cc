#include "hx_plugin_editor.h"

void
hx_plugin_editor_set_event_loop (PBD::EventLoop*)
{
}

bool
hx_plugin_editor_open (
    std::shared_ptr<ARDOUR::PluginInsert>,
    std::string const&,
    HxPluginEditorState& out_state,
    std::string&         error_out)
{
	out_state = HxPluginEditorState{};
	error_out = "Native plug-in editor windows are not yet supported on this platform";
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
	return HxPluginEditorState{};
}

void
hx_plugin_editor_close_all ()
{
}
