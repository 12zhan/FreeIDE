#pragma once

#include "../plugin-sdk/freeide_project.h"
#include <huxerui/huxerui.h>

namespace folio {

// Environment nodes are transparent and cannot carry layout modifiers.
inline huxerui::View ProjectPanelBody(freeide::plugins::ProjectContext project, huxerui::View body) {
  using namespace huxerui;
  return Column{ProvideEnvironment(std::move(project), std::move(body).With(Grow()))}
      .With(Grow(), ClipChildren(), CrossAlign(CrossAxisAlignment::Stretch));
}

inline huxerui::View LeftWorkbenchRail(huxerui::View upper, huxerui::View bottom_panels, huxerui::View settings) {
  using namespace huxerui;
  return Column{
      upper ? Column{std::move(upper).With(Grow())}.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch))
            : Spacer().With(Grow()),
      std::move(bottom_panels),
      std::move(settings),
  }.With(CrossAlign(CrossAxisAlignment::Center)).Key("workbench-rail-left");
}

// Keep the editor in the same split slot when the bottom panel opens or closes.
inline huxerui::View EditorWithBottomPanel(huxerui::View editor, bool has_bottom_panels, huxerui::View panel,
                                          huxerui::Frame panel_frame, std::function<void(float)> resize) {
  using namespace huxerui;
  if (!has_bottom_panels) return editor;
  const bool panel_open = static_cast<bool>(panel);
  return SplitLayout{
      Column{std::move(editor).With(Grow())}
          .With(Grow(), Frame{.min_height = 120.0F}, CrossAlign(CrossAxisAlignment::Stretch)).Key("editor-pane"),
      panel_open ? Column{std::move(panel).With(Grow())}
          .With(panel_frame, CrossAlign(CrossAxisAlignment::Stretch)).Key("bottom-panel") : View{},
  }.Orientation(Axis::Vertical).OnChanged([resize = std::move(resize)](const std::vector<SplitChange>& changes) {
    for (const auto& change : changes) {
      if (change.index == 1 && change.frame.height) resize(*change.frame.height);
    }
  });
}

} // namespace folio
