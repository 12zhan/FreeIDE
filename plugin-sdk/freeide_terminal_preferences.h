#pragma once
#include <string>

namespace freeide::plugins {
// Live composition preferences for the bundled terminal. Session history limits
// apply to newly created sessions; view appearance updates without restarting.
struct TerminalPreferences {
    std::string font_family;
    int font_size = 14;
    int scrollback_lines = 10000;
    bool follow_theme = true;
    static TerminalPreferences Default() { return {}; }
    bool operator==(const TerminalPreferences&) const = default;
};
} // namespace freeide::plugins
