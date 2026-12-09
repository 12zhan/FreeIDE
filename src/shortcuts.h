#pragma once

#include <map>
#include <optional>
#include <string>

#include <span>
#include <string_view>
#include <vector>

#include <huxerui/event.h>
#include <huxerui/resource.h>

namespace folio {

enum class FolioCommand { NewDocument, OpenFile, Save, SaveAs, Find, FindReplace, ToggleSidebar, Settings, OpenCommandPalette };

struct KeyCombination {
  huxerui::Key key;
  huxerui::KeyModifiers modifiers;

  bool operator==(const KeyCombination&) const = default;
};

/// Stable identity and default bindings for a workbench action.
struct ShortcutCommand {
  std::string_view id;
  std::string_view label;
  FolioCommand command;
  std::span<const KeyCombination> defaults;
  std::string_view search_aliases{};
};

using ShortcutKeys = std::vector<KeyCombination>;

/// An absent entry inherits defaults. An empty list explicitly disables the command's shortcuts.
using ShortcutOverrides = std::map<std::string, ShortcutKeys, std::less<>>;

struct ShortcutConflict {
  const ShortcutCommand* owner;
  KeyCombination keys;

  bool operator==(const ShortcutConflict&) const = default;
};

struct ShortcutChange {
  ShortcutOverrides overrides;
  std::vector<ShortcutConflict> conflicts;
};

struct WindowKeyBinding {
  KeyCombination keys;
  FolioCommand command;
};

struct ResolvedShortcuts {
  std::vector<WindowKeyBinding> window;
};

std::span<const ShortcutCommand> ShortcutCommands();
huxerui::StringVariant CommandLabel(const ShortcutCommand& command);
std::span<const KeyCombination> EffectiveShortcuts(
    const ShortcutOverrides& overrides, const ShortcutCommand& command);

/// Plans a change without mutating settings. Null restores defaults; an empty list clears the shortcut.
/// Conflicting commands retain each effective binding outside the replacement list.
ShortcutChange PlanShortcutChange(const ShortcutOverrides& current, const ShortcutCommand& target,
                                  const std::optional<ShortcutKeys>& replacement);

/// Discards ambiguous saved overrides and preserves valid custom shortcuts when defaults change.
void ReconcileShortcutOverrides(ShortcutOverrides& overrides);
ResolvedShortcuts ResolveShortcuts(const ShortcutOverrides& overrides);

/// Parses the platform-independent setting value, including an explicit unbinding written as "none".
std::optional<ShortcutKeys> ParseShortcutKeys(std::string_view value);
std::string SerializeShortcutKeys(std::span<const KeyCombination> keys);

/// Returns an error for a combination the recorder cannot assign. An empty string means it can be assigned.
std::string_view ShortcutRecordingError(KeyCombination keys);
std::string ShortcutLabel(KeyCombination keys);
std::string PreferredShortcutLabel(std::span<const KeyCombination> keys);

} // namespace folio
