#pragma once

#include <huxerui/file.h>

#include <memory>
#include <optional>
#include <string>

namespace freeide::plugins {

/// The mounted project selected by the current workbench window. Read from the
/// HuxerUI environment during composition. An empty id means no open project.
struct ProjectContext {
  std::string id;
  std::string name;
  std::shared_ptr<const huxerui::FileReference> reference;
  std::optional<huxerui::File> local_directory;

  static ProjectContext Default() { return {}; }
  bool operator==(const ProjectContext&) const = default;
};

} // namespace freeide::plugins
