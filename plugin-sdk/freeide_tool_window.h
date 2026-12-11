#pragma once

#include <huxerui/task.h>
#include <huxerui/view.h>

namespace freeide::plugins {
// A retained tool instance belongs to one workbench window. Hiding its view must
// not destroy sessions. The owner awaits CloseAsync before releasing the instance.
class ToolWindow {
public:
    virtual ~ToolWindow() = default;
    virtual huxerui::View Content() = 0;
    virtual huxerui::Task<void> CloseAsync() = 0;
};
// Shared interface for statically bundled FreeIDE tool modules. This is not a
// registered PluginKit extension point or a dynamically installable HPK contract.
} // namespace freeide::plugins
