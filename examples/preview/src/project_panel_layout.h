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

} // namespace folio
