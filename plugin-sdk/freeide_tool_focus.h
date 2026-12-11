#pragma once
#include <functional>

namespace freeide::plugins {
// A window-scoped composition environment callback for bundled tool views.
// Report keyboard focus only for the interactive tool body, not its toolbar.
struct ToolFocusContext {
    std::function<void(bool)> changed;
    const void* identity = nullptr;
    static ToolFocusContext Default() { return {}; }
    bool operator==(const ToolFocusContext& other) const { return identity == other.identity; }
};
} // namespace freeide::plugins
