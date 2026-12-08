#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/task.h>

namespace folio {

struct RegistryPlugin {
  std::string id;
  std::string version;
  std::string description;
  std::string author;
  std::string url;
  std::string sha256;
  bool operator==(const RegistryPlugin&) const = default;
};

#ifdef FREEIDE_HAS_PLUGINKIT
// Registry versions use three canonical numeric components.
bool IsNewerPluginVersion(std::string_view candidate, std::string_view installed);
huxerui::Task<std::vector<RegistryPlugin>> FetchPluginRegistry();
huxerui::Task<std::vector<std::uint8_t>> DownloadRegistryPlugin(RegistryPlugin plugin);
#endif

} // namespace folio
