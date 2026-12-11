#include "workspace_store.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <set>

#include <huxerui/app.h>
#include <nlohmann/json.hpp>

using namespace huxerui;

namespace folio {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceLocation, path, writable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceFolderRecord, id, name, location, recent_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceTabRecord, id, name, location, folder, relative)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceWindowRecord, id, folders, tabs, selected, sidebar_width,
                                               sidebar_visible, files_open, recents_open,
                                               left_panel, right_panel, right_panel_width,
                                               bottom_panel, bottom_panel_height)
NLOHMANN_JSON_SERIALIZE_ENUM(RecentKind, {{RecentKind::File, "file"}, {RecentKind::Folder, "folder"}})
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceRecentRecord, id, name, location, kind)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceRecord, active_window, windows, recent)

namespace {

using Json = nlohmann::json;
constexpr auto workspace_file = "workspace.json";
constexpr auto staged_file = "workspace.json.tmp";
constexpr auto legacy_file = "workspace.json.legacy";

void NormalizeBottomPanelHeight(WorkspaceWindowRecord& window) {
  window.bottom_panel_height = std::isfinite(window.bottom_panel_height)
      ? std::clamp(window.bottom_panel_height, min_bottom_panel_height, max_bottom_panel_height)
      : default_bottom_panel_height;
}

bool ValidComponent(const std::string& name) {
  return !name.empty() && name != "." && name != ".." && name.find('/') == name.npos && name.find('\0') == name.npos
#if defined(_WIN32)
      && name.find_first_of("\\:") == name.npos
#endif
      ;
}

bool ValidLocation(const WorkspaceLocation& location) {
  const auto& path = location.path;
  return path.empty() || (path.find('\0') == path.npos && std::filesystem::path(std::u8string_view(
      reinterpret_cast<const char8_t*>(path.data()), path.size())).is_absolute());
}

bool HasLegacyReference(const Json& item, const char* key) {
  const auto value = item.find(key);
  return value != item.end() && !value->is_null() && (!value->is_string() || !value->get_ref<const std::string&>().empty());
}

void FilterLegacyRecords(Json& json, bool& preserve_legacy) {
  std::set<std::string> packages;
  if (auto recent = json.find("recent"); recent != json.end() && recent->is_array()) {
    std::erase_if(recent->get_ref<Json::array_t&>(), [&](const Json& item) {
      if (!item.is_object()) return true;
      const auto kind = item.find("kind");
      const bool package = kind != item.end() && *kind == "package";
      if (package) {
        const auto location = item.find("location");
        if (location != item.end() && location->is_object()) {
          const auto path = location->find("path");
          if (path != location->end() && path->is_string()) packages.insert(path->get<std::string>());
        }
      }
      const bool legacy = package || HasLegacyReference(item, "library_document");
      preserve_legacy |= legacy;
      return legacy;
    });
  }
  if (auto windows = json.find("windows"); windows != json.end() && windows->is_array()) {
    for (auto& window : *windows) {
      if (!window.is_object()) continue;
      preserve_legacy |= window.contains("library_expanded") || window.contains("showing_outline");
      const auto tabs = window.find("tabs");
      if (tabs == window.end() || !tabs->is_array()) continue;
      std::erase_if(tabs->get_ref<Json::array_t&>(), [&](const Json& tab) {
        if (!tab.is_object()) return true;
        preserve_legacy |= tab.contains("attachments") || tab.contains("reading_position") || tab.contains("read_only");
        if (HasLegacyReference(tab, "library_document") || HasLegacyReference(tab, "package")) {
          preserve_legacy = true;
          return true;
        }
        // Earlier versions inferred locally opened document packages from package history.
        const auto location = tab.find("location");
        const auto attachments = tab.find("attachments");
        if (location == tab.end() || !location->is_object() || attachments == tab.end() || !attachments->is_object()) {
          return false;
        }
        const auto path = location->find("path");
        const auto parent = attachments->find("path");
        if (path == location->end() || !path->is_string() || parent == attachments->end() || !parent->is_string() ||
            !packages.contains(parent->get_ref<const std::string&>())) {
          return false;
        }
        const File file(path->get<std::string>());
        return (file.Name() == "article.md" || file.Name() == "article.json") && file.Parent() &&
            file.Parent()->Path() == parent->get_ref<const std::string&>();
      });
    }
  }
}

WorkspaceRecord Load(const std::optional<File>& directory, bool& preserve_legacy) {
  if (!directory) return {};
  const auto text = directory->Child(workspace_file).ReadString();
  if (!text.Succeeded()) return {};
  try {
    auto json = Json::parse(text.Value());
    if (json.value("version", 0) != 1) return {};
    FilterLegacyRecords(json, preserve_legacy);
    auto record = json.get<WorkspaceRecord>();
    std::set<std::string> windows;
    std::set<std::uint64_t> tabs;
    constexpr auto max_id = std::numeric_limits<std::uint64_t>::max();
    for (auto& window : record.windows) {
      NormalizeBottomPanelHeight(window);
      if (window.id.empty() || !windows.insert(window.id).second || !std::isfinite(window.sidebar_width) ||
          !std::isfinite(window.right_panel_width)) {
        return {};
      }
      std::set<std::uint64_t> folders;
      for (const auto& folder : window.folders) {
        if (folder.id == 0 || folder.id == max_id || folder.name.empty() || !folders.insert(folder.id).second ||
            !ValidLocation(folder.location)) {
          return {};
        }
      }
      std::erase_if(window.tabs, [&](const WorkspaceTabRecord& tab) {
        return tab.id == 0 || tab.id == max_id || tab.name.empty() || !ValidLocation(tab.location) ||
            (tab.folder && (!folders.contains(tab.folder) || tab.relative.empty())) ||
            !std::ranges::all_of(tab.relative, ValidComponent) || !tabs.insert(tab.id).second;
      });
      if (std::ranges::find(window.tabs, window.selected, &WorkspaceTabRecord::id) == window.tabs.end()) {
        window.selected = window.tabs.empty() ? 0 : window.tabs.front().id;
      }
    }
    if (!record.windows.empty() && !windows.contains(record.active_window)) {
      record.active_window = record.windows.front().id;
    }
    if (!json.contains("recent")) {
      // Previously mounted folders move to history when mounts become temporary.
      for (auto& window : record.windows) {
        for (auto& folder : window.folders) {
          const auto existing = std::ranges::find_if(record.recent, [&](const WorkspaceRecentRecord& item) {
            return !folder.location.path.empty() && item.location.path == folder.location.path;
          });
          if (existing != record.recent.end()) {
            folder.recent_id = existing->id;
          } else {
            folder.recent_id = window.id + "-folder-" + std::to_string(folder.id);
            record.recent.push_back({folder.recent_id, folder.name, folder.location, RecentKind::Folder});
          }
        }
      }
    }
    std::set<std::string> recent_ids;
    std::erase_if(record.recent, [&](const WorkspaceRecentRecord& item) {
      return item.id.empty() || item.name.empty() || !ValidLocation(item.location) || !recent_ids.insert(item.id).second;
    });
    constexpr std::size_t recent_limit = 24;
    if (record.recent.size() > recent_limit) record.recent.resize(recent_limit);
    return record;
  } catch (const Json::exception&) {
    return {};
  } catch (const std::filesystem::filesystem_error&) {
    return {};
  }
}

std::string Encode(const WorkspaceRecord& record) {
  Json json = record;
  json["version"] = 1;
  return json.dump(2, ' ', false, Json::error_handler_t::replace);
}

#if defined(__EMSCRIPTEN__)
Task<void> WriteWorkspace(File directory, State<WorkspaceRecord> record, State<bool> writing, State<bool> failed,
                          bool preserve_legacy) {
  const auto staged = directory.Child(staged_file);
  const auto destination = directory.Child(workspace_file);
  if (preserve_legacy) {
    const auto legacy = directory.Child(legacy_file);
    const auto backup = co_await legacy.StatAsync();
    if ((!backup.Succeeded() || backup.Value().type != FileType::File) && !(co_await destination.CopyToAsync(legacy, false))) {
      failed = true;
      writing = false;
      co_return;
    }
  }
  while (true) {
    const auto snapshot = record.Get();
    const bool written = (co_await directory.CreateDirectoriesAsync()) &&
        (co_await staged.WriteStringAsync(Encode(snapshot))) && (co_await staged.MoveToAsync(destination, true));
    if (!written) {
      (void)co_await staged.DeleteAsync();
    }
    failed = !written;
    if (snapshot == record.Get()) {
      writing = false;
      co_return;
    }
  }
}
#else
bool WriteWorkspace(const File& directory, const WorkspaceRecord& record, bool preserve_legacy) {
  const auto destination = directory.Child(workspace_file);
  if (preserve_legacy) {
    const auto legacy = directory.Child(legacy_file);
    const auto backup = legacy.Stat();
    if ((!backup.Succeeded() || backup.Value().type != FileType::File) && !destination.CopyTo(legacy, false)) {
      return false;
    }
  }
  const auto staged = directory.Child(staged_file);
  if (directory.CreateDirectories() && staged.WriteString(Encode(record)) && staged.MoveTo(destination, true)) {
    return true;
  }
  (void)staged.Delete();
  return false;
}
#endif

} // namespace

WorkspaceStore::WorkspaceStore(std::optional<File> directory)
    : directory_(std::move(directory)), record_(Load(directory_, preserve_legacy_)) {}

void WorkspaceStore::Set(WorkspaceRecord record) {
  for (auto& window : record.windows) NormalizeBottomPanelHeight(window);
  if (record == record_.Get() && !write_failed_.Get()) return;
  record_ = std::move(record);
  if (!directory_) return;
#if defined(__EMSCRIPTEN__)
  if (!writing_.Get()) {
    writing_ = true;
    UseApplicationTaskScope().Launch(WriteWorkspace(*directory_, record_, writing_, write_failed_, preserve_legacy_));
  }
#else
  write_failed_ = !WriteWorkspace(*directory_, record_.Get(), preserve_legacy_);
#endif
}

} // namespace folio
