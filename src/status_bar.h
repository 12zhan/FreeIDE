#pragma once
#include <huxerui/huxerui.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace folio {
// Local UI data stays usable without the desktop plugin SDK (including Android).
struct StatusBarAction {
  std::string id;
  std::string text;
  bool enabled = true;
  std::optional<bool> checked;
  std::function<void()> activate;
};
struct StatusBarEntry {
  std::string id;
  std::string text;
  std::string tooltip;
  std::optional<huxerui::ImageAsset> icon;
  bool right = false;
  int priority = 0;
  bool enabled = true;
  std::function<void()> activate;
  std::vector<StatusBarAction> actions;
};
huxerui::View EditorStatusBar(std::vector<StatusBarEntry> entries);
} // namespace folio
