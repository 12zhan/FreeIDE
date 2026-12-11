#pragma once

#include "freeide_tool_window.h"
#include <memory>

namespace freeide::plugins {
namespace detail { struct TerminalToolModel; }

// One instance belongs to one workbench window. Construct on the UI thread,
// retain while hidden, and await CloseAsync before releasing the window owner.
class BuiltinTerminal final : public ToolWindow {
public:
    BuiltinTerminal();
    ~BuiltinTerminal() override;
    huxerui::View Content() override;
    huxerui::Task<void> CloseAsync() override;

private:
    std::shared_ptr<detail::TerminalToolModel> model_;
};

std::shared_ptr<ToolWindow> CreateTerminalTool();
} // namespace freeide::plugins
