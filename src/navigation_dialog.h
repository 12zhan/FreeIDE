#pragma once

#include <huxerui/huxerui.h>
#include <functional>
#include <string>
#include <vector>

namespace folio {

struct NavigationPage {
  std::string id;
  huxerui::StringVariant title;
  std::vector<huxerui::StringVariant> keywords;
  std::function<huxerui::View(huxerui::DialogContext)> content;
  // Pages with their own scroll regions receive the bounded detail area.
  bool manages_scrolling = false;
};

huxerui::View NavigationDialog(huxerui::DialogContext context, huxerui::StringVariant title,
                              std::vector<NavigationPage> pages, std::string initial_page,
                              huxerui::View footer = {});

} // namespace folio
