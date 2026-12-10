#pragma once

#include <huxerui/resource.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace freeide::plugins {

// Status registration is scoped to one plugin in one editor, on the UI thread.
enum class StatusBarSide { Left, Right };

struct StatusAction {
    // Stable identity within this item's popup; follows the same rules as item IDs.
    std::string id;
    std::string text;
    bool enabled = true;
    // nullopt is a plain action; false/true render an unchecked/checked action.
    std::optional<bool> checked;
    std::function<void()> activate;
};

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
    // Nonempty actions open a popup instead of invoking the direct fallback above.
    // Append new fields here to preserve source compatibility with old aggregates.
    std::vector<StatusAction> actions;
};
using StatusBarItem = StatusItem;

// Hosts accept at most 32 entries per plugin/editor. IDs and text are bounded
// to 128 UTF-8 bytes, tooltips to 512; oversized values are rejected. Entries
// and callbacks are removed before Detach and before the plugin handle releases.
// Each entry accepts at most 16 actions with unique local IDs and labels bounded
// to 128 UTF-8 bytes. Invalid or duplicate actions reject the entire publication.
// Retained host UI actions resolve the current entry/action IDs and become inert
// when disabled, removed, or detached.

} // namespace freeide::plugins
