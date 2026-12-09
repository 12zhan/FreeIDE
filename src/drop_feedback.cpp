#include "drop_feedback.h"

#include <algorithm>
#include <array>
#include <string>

namespace folio {
using namespace huxerui;

std::optional<DropHit> DropLayout::Hit(Point point, bool split_edges) const {
  std::optional<DropHit> viewport;
  std::optional<DropHit> editor;
  for (const auto& [id, hit] : areas_) {
    if (hit.bounds.IsEmpty() || !hit.bounds.Contains(point)) continue;
    if (hit.area.kind == DropArea::Kind::TreeViewport) viewport = hit;
    if (hit.area.kind == DropArea::Kind::Editor) editor = hit;
  }
  if (!viewport) {
    if (!split_edges || !editor || !editor->area.editor) return editor;
    auto& bounds = editor->bounds;
    const std::array distances{
        (point.x - bounds.x) / bounds.width,
        (bounds.x + bounds.width - point.x) / bounds.width,
        (point.y - bounds.y) / bounds.height,
        (bounds.y + bounds.height - point.y) / bounds.height,
    };
    const auto closest = std::ranges::min_element(distances);
    if (*closest >= 0.24F) return editor;
    switch (closest - distances.begin()) {
    case 0:
      editor->placement = DockPlacement::Left;
      bounds.width *= 0.5F;
      break;
    case 1:
      editor->placement = DockPlacement::Right;
      bounds.width *= 0.5F;
      bounds.x += bounds.width;
      break;
    case 2:
      editor->placement = DockPlacement::Top;
      bounds.height *= 0.5F;
      break;
    case 3:
      editor->placement = DockPlacement::Bottom;
      bounds.height *= 0.5F;
      bounds.y += bounds.height;
      break;
    }
    return editor;
  }
  for (const auto& [id, hit] : areas_) {
    if (hit.area.kind != DropArea::Kind::Directory && hit.area.kind != DropArea::Kind::FileRow) continue;
    const auto visible = hit.bounds.Intersection(viewport->bounds);
    if (visible.IsEmpty() || point.y < visible.y || point.y >= visible.y + visible.height) continue;
    if (!hit.area.writable) return {};
    if (hit.area.kind == DropArea::Kind::FileRow) {
      for (const auto& [folder_id, folder] : areas_) {
        if (folder.area.kind != DropArea::Kind::Directory || folder.area.directory != hit.area.directory) continue;
        const auto parent = folder.bounds.Intersection(viewport->bounds);
        if (!parent.IsEmpty()) {
          return DropHit{hit.area, {viewport->bounds.x, parent.y, viewport->bounds.width, parent.height}};
        }
      }
    }
    return DropHit{hit.area, {viewport->bounds.x, visible.y, viewport->bounds.width, visible.height}};
  }
  return {};
}

std::optional<DropHit> DropLayout::HitTab(Point point) const {
  for (const auto& [id, strip] : areas_) {
    if (strip.area.kind != DropArea::Kind::EditorTabStrip || !strip.bounds.Contains(point)) continue;
    std::optional<DropHit> last;
    for (const auto& [tab_id, tab] : areas_) {
      if (tab.area.kind != DropArea::Kind::EditorTab || tab.area.group_anchor != strip.area.editor) continue;
      const auto visible = tab.bounds.Intersection(strip.bounds);
      if (visible.IsEmpty()) continue;
      if (visible.Contains(point)) {
        const bool before = point.x < tab.bounds.x + tab.bounds.width * 0.5F;
        const float width = std::min(3.0F, visible.width);
        const Rect mark{before ? visible.x : visible.x + visible.width - width, visible.y, width, visible.height};
        return DropHit{tab.area, mark, before ? DockPlacement::TabBefore : DockPlacement::TabAfter};
      }
      if (!last || visible.x > last->bounds.x) last = DropHit{tab.area, visible};
    }
    if (last && point.x >= last->bounds.x + last->bounds.width) {
      const auto& bounds = last->bounds;
      const float width = std::min(3.0F, bounds.width);
      return DropHit{last->area, {bounds.x + bounds.width - width, bounds.y, width, bounds.height}};
    }
    return strip;
  }
  auto editor = Hit(point);
  return editor && editor->area.kind == DropArea::Kind::Editor ? editor : std::nullopt;
}

void TrackDropArea::Extension::Update(ViewNode&, const TrackDropArea& value) {
  if (value_.layout != value.layout) value_.layout->Erase(this);
  value_ = value;
}

NodeExtension::PaintInvalidation TrackDropArea::Extension::PrepareGeometry(ViewNode& node, TextMeasurer&) {
  if (node.IsEnabled() && node.PresentationOpacity() > 0.0F) {
    value_.layout->Set(this, {value_.area, node.PresentationBounds()});
  } else {
    value_.layout->Erase(this);
  }
  return PaintInvalidation::None;
}

void PaintDropFeedback::Extension::Update(ViewNode&, const PaintDropFeedback& value) {
  if (value != value_) {
    value_ = value;
    InvalidatePaint();
  }
}

void PaintDropFeedback::Extension::PaintAboveContent(const ViewNode& node, PaintContext& paint) const {
  if (!value_.feedback) return;
  const auto& [preview, hit] = *value_.feedback;
  const auto bounds = node.Bounds();
  if (hit) {
    const auto origin = node.WindowToLocal({hit->bounds.x, hit->bounds.y});
    if (origin) {
      const Rect local = Rect{origin->x, origin->y, hit->bounds.width, hit->bounds.height}.Intersection(bounds);
      if (!local.IsEmpty()) {
        auto fill = value_.accent;
        fill.alpha = 0.18F;
        paint.DrawRect(local, fill, CornerRadii{3.0F});
        paint.DrawBorder(local, value_.accent, {.width = 2.0F}, CornerRadii{3.0F});
      }
    }
  }
  // The internal tab drag has its own full-tab preview.
  if (preview.count == 0) return;
  const auto cursor = node.WindowToLocal(preview.point);
  if (!cursor || !bounds.Contains(*cursor)) return;
  const bool multiple = preview.count > 1;
  const float badge_width = multiple ? 54.0F : 28.0F;
  const auto place = [](float coordinate, float extent, float size) {
    return std::clamp(coordinate + 15.0F + size <= extent ? coordinate + 15.0F : coordinate - size - 4.0F,
                      0.0F, std::max(0.0F, extent - size));
  };
  const Rect badge{place(cursor->x, bounds.width, badge_width), place(cursor->y, bounds.height, 28.0F), badge_width, 28.0F};
  paint.DrawRect(badge, value_.background, CornerRadii{6.0F});
  paint.DrawBorder(badge, hit ? value_.accent : value_.foreground, {.width = 1.0F}, CornerRadii{6.0F});
  const auto tint = hit ? value_.accent : value_.foreground;
  const auto& icon = preview.kind == DesktopDropKind::File ? value_.file : value_.folder;
  paint.DrawImage(icon, {badge.x + 5.0F, badge.y + 5.0F, 18.0F, 18.0F}, tint);
  if (multiple) {
    const auto count = preview.count > 99 ? "99+" : std::to_string(preview.count);
    paint.DrawText({badge.x + 26.0F, badge.y + 5.0F, 25.0F, 20.0F}, count,
                   {Font::Monospace(11.0F), value_.foreground});
  }
}

} // namespace folio
