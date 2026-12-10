#pragma once

#include <huxerui/resource.h>
#include <functional>
#include <optional>
#include <string>

namespace freeide::plugins {

// Status registration is scoped to one plugin in one editor, on the UI thread.
enum class StatusBarSide { Left, Right };

struct StatusItem {
    // Local stable identity (lowercase letters, digits, '.', '_' or '-'). The host
    // qualifies it as package-id:local-id. Publishing the same id replaces it.
    std::string id;
    std::string text;
    std::string tooltip;
    std::optional<huxerui::ImageAsset> icon;
    StatusBarSide side = StatusBarSide::Left;
    int priority = 0; // Higher priorities appear first within a side.
    bool enabled = true;
    std::function<void()> activate;
};
using StatusBarItem = StatusItem;

// Hosts accept at most 32 entries per plugin/editor. IDs and text are bounded
// to 128 UTF-8 bytes, tooltips to 512; oversized values are rejected. Entries
// and callbacks are removed before Detach and before the plugin handle releases.
// Retained host UI actions resolve the current entry and become inert on detach.

} // namespace freeide::plugins
