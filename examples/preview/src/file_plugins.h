#pragma once

#ifdef FREEIDE_HAS_PLUGINKIT
#include <freeide_icon_theme.h>
#include <huxerui/pluginkit.h>
#include <huxerui/state.h>

#include "file_source.h"

namespace folio {

struct FilePluginRule {
  huxerui::pluginkit::ExtensionInfo extension;
  std::vector<std::string> suffixes;
  std::string icon;
};

class FilePlugins : public std::enable_shared_from_this<FilePlugins> {
public:
  FilePlugins(const huxerui::File& profile, huxerui::TaskScope tasks);

  huxerui::pluginkit::PluginManager manager;
  huxerui::State<bool> ready{false};
  huxerui::State<std::uint64_t> revision{0};
  std::string startup_error;
  enum class PackageWork { Idle, Inspecting, Installing, Changing };
  huxerui::State<PackageWork> package_work{PackageWork::Idle};

  huxerui::Task<void> Initialize();
  huxerui::Task<void> Install(huxerui::File directory, std::string digest);
  const std::vector<huxerui::pluginkit::PluginInfo>& Catalog() const;
  void Refresh();
  std::string_view Icon(std::string_view name) const;
  std::optional<huxerui::ImageAsset> ThemedIcon(const freeide::plugins::IconRequest& request);
  huxerui::Task<void> SetEnabled(std::string id, bool enabled);
  huxerui::Task<void> Uninstall(std::string id, std::string digest);
  huxerui::Task<std::optional<std::string>> Open(FileSource source);

private:
  void ReleaseIconThemes();
  std::vector<huxerui::pluginkit::PluginInfo> catalog_;
  std::vector<FilePluginRule> rules_;
  std::optional<huxerui::pluginkit::ExtensionHandle<freeide::plugins::IconTheme>> icon_theme_;
};

void ValidateFilePlugin(const huxerui::pluginkit::PackageInfo& package);

} // namespace folio
#endif
