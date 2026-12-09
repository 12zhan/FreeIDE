#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>

#include <huxerui/huxerui.h>

#include "desktop_drop.h"

namespace folio {

struct DropArea {
  enum class Kind { Editor, Directory, FileRow, TreeViewport, EditorTab, EditorTabStrip };
  Kind kind;
  std::uint64_t directory = 0;
  bool writable = true;
  // Document ID for an editor surface or tab. Zero denotes the empty editor.
  std::uint64_t editor = 0;
  // Associates a tab with the scroll viewport of its group.
  std::uint64_t group_anchor = 0;
  bool operator==(const DropArea&) const = default;
};

struct DropHit {
  DropArea area;
  huxerui::Rect bounds;
  huxerui::DockPlacement placement = huxerui::DockPlacement::TabAfter;
  bool operator==(const DropHit&) const = default;
};

class DropLayout {
 public:
  std::optional<DropHit> Hit(huxerui::Point point, bool split_edges = true) const;
  std::optional<DropHit> HitTab(huxerui::Point point) const;
  void Set(const void* id, DropHit hit) { areas_.insert_or_assign(id, std::move(hit)); }
  void Erase(const void* id) { areas_.erase(id); }

 private:
  std::map<const void*, DropHit> areas_;
};

struct TrackDropArea {
  class Extension;
  std::shared_ptr<DropLayout> layout;
  DropArea area;
  bool operator==(const TrackDropArea&) const = default;
};

class TrackDropArea::Extension final : public huxerui::NodeExtension {
 public:
  Extension(huxerui::ViewNode&, const TrackDropArea& value) : value_(value) {}
  ~Extension() override { value_.layout->Erase(this); }
  void Update(huxerui::ViewNode&, const TrackDropArea& value);
  PaintInvalidation PrepareGeometry(huxerui::ViewNode& node, huxerui::TextMeasurer&) override;

 private:
  TrackDropArea value_;
};

struct DropFeedback {
  DesktopDropPreview preview;
  std::optional<DropHit> hit;
  bool operator==(const DropFeedback&) const = default;
};

struct PaintDropFeedback {
  class Extension;
  std::optional<DropFeedback> feedback;
  huxerui::Color accent;
  huxerui::Color background;
  huxerui::Color foreground;
  huxerui::VectorAsset file;
  huxerui::VectorAsset folder;
  bool operator==(const PaintDropFeedback&) const = default;
};

class PaintDropFeedback::Extension final : public huxerui::NodeExtension {
 public:
  Extension(huxerui::ViewNode&, const PaintDropFeedback& value) : value_(value) {}
  void Update(huxerui::ViewNode&, const PaintDropFeedback& value);
  void PaintAboveContent(const huxerui::ViewNode& node, huxerui::PaintContext& paint) const override;

 private:
  PaintDropFeedback value_;
};

} // namespace folio
