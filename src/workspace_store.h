#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/file.h>
#include <huxerui/state.h>

namespace folio {

/// A local path with the access mode of the original selection. An empty path requires a picker grant.
struct WorkspaceLocation {
  std::string path;
  bool writable = false;
  bool operator==(const WorkspaceLocation&) const = default;
};

struct WorkspaceFolderRecord {
  std::uint64_t id = 0;
  std::string name;
  WorkspaceLocation location;
  std::string recent_id;
  bool operator==(const WorkspaceFolderRecord&) const = default;
};

struct WorkspaceTabRecord {
  std::uint64_t id = 0;
  std::string name;
  WorkspaceLocation location;
  /// A mounted folder and the file's path components beneath it, including the filename.
  std::uint64_t folder = 0;
  std::vector<std::string> relative;
  bool operator==(const WorkspaceTabRecord&) const = default;
};

inline constexpr float default_bottom_panel_height = 240.0F;
inline constexpr float min_bottom_panel_height = 96.0F;
inline constexpr float max_bottom_panel_height = 480.0F;

struct WorkspaceWindowRecord {
  std::string id;
  /// Directory references kept for restoring open tabs that were opened from them.
  std::vector<WorkspaceFolderRecord> folders;
  std::vector<WorkspaceTabRecord> tabs;
  std::uint64_t selected = 0;
  float sidebar_width = 260.0F;
  bool sidebar_visible = true;
  bool files_open = true;
  bool recents_open = true;
  std::string left_panel;
  std::string right_panel;
  float right_panel_width = 260.0F;
  std::string bottom_panel;
  float bottom_panel_height = default_bottom_panel_height;
  bool operator==(const WorkspaceWindowRecord&) const = default;
};

enum class RecentKind { File, Folder };

struct WorkspaceRecentRecord {
  std::string id;
  std::string name;
  WorkspaceLocation location;
  RecentKind kind = RecentKind::File;
  bool operator==(const WorkspaceRecentRecord&) const = default;
};

struct WorkspaceRecord {
  std::string active_window;
  std::vector<WorkspaceWindowRecord> windows;
  std::vector<WorkspaceRecentRecord> recent;
  bool operator==(const WorkspaceRecord&) const = default;
};

/// Stores window and file locations in the application directory, independently of document contents.
class WorkspaceStore {
public:
  explicit WorkspaceStore(std::optional<huxerui::File> directory);

  const WorkspaceRecord& Get() const { return record_.Get(); }
  bool WriteFailed() const { return write_failed_.Get(); }
  void Set(WorkspaceRecord record);

private:
  std::optional<huxerui::File> directory_;
  bool preserve_legacy_ = false;
  huxerui::State<WorkspaceRecord> record_;
  huxerui::State<bool> write_failed_{false};
#if defined(__EMSCRIPTEN__)
  huxerui::State<bool> writing_{false};
#endif
};

} // namespace folio
