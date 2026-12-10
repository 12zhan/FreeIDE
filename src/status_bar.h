#pragma once
#include <huxerui/huxerui.h>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace folio {
struct StatusBarEntry {
  std::string id;
  std::string text;
  std::string tooltip;
  std::optional<huxerui::ImageAsset> icon;
  bool right = false;
  int priority = 0;
  bool enabled = true;
  std::function<void()> activate;
};
huxerui::View EditorStatusBar(std::vector<StatusBarEntry> entries);
} // namespace folio
