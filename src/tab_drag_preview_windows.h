#pragma once

#if defined(_WIN32)
#include <functional>
#include <string>

#include <huxerui/color.h>
#include <huxerui/window.h>

namespace folio {

struct WindowsTabDragPreview {
  std::u8string name;
  std::u8string parent;
  bool code = false;
  bool dirty = false;
  huxerui::Color background;
  huxerui::Color border;
  huxerui::Color foreground;
  huxerui::Color secondary;
  huxerui::Color accent;
};

std::function<void()> StartWindowsTabDragPreview(huxerui::WindowHandle window, WindowsTabDragPreview preview);

} // namespace folio
#endif
