#pragma once

#ifdef FREEIDE_HAS_PLUGINKIT
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <freeide_icon_theme.h>
#include <freeide_side_panel.h>
#include <huxerui/pluginkit.h>
#include <huxerui/state.h>

#include "file_source.h"

namespace folio {

struct FilePluginRule {
  huxerui::pluginkit::ExtensionInfo extension;
  std::vector<std::string> suffixes;
  std::string icon;
};

struct SidePanelInfo {
  std::string id; // Package ID + ":" + manifest panel ID.
  std::string title;
  freeide::plugins::SidePanelSide side;
  std::string icon;
};

using SidePanelHandle = huxerui::pluginkit::ExtensionHandle<freeide::plugins::SidePanel>;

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
  huxerui::Task<huxerui::pluginkit::UpgradeStatus> Install(huxerui::File directory, std::string digest,
      std::optional<std::string> installed_digest);
  const std::vector<huxerui::pluginkit::PluginInfo>& Catalog() const;
  void Refresh();
  std::string_view Icon(std::string_view name) const;
  std::optional<huxerui::ImageAsset> ThemedIcon(const freeide::plugins::IconRequest& request);
  const std::vector<SidePanelInfo>& SidePanels() const;
  // Call on the UI thread. Keep the handle alive until the view and its callbacks have detached.
  std::shared_ptr<SidePanelHandle> CreateSidePanel(std::string_view id);
  // The host sets package_work to Changing and removes mounted panels before changing a package.
  huxerui::Task<void> SetEnabled(std::string id, bool enabled);
  huxerui::Task<void> Uninstall(std::string id, std::string digest);
  huxerui::Task<std::optional<std::string>> Open(FileSource source);

private:
  void ReleaseIconThemes();
  huxerui::Task<void> WaitForSidePanels(std::string plugin_id);
  std::vector<huxerui::pluginkit::PluginInfo> catalog_;
  std::vector<FilePluginRule> rules_;
  std::vector<SidePanelInfo> side_panels_;
  std::map<std::string, huxerui::pluginkit::ExtensionInfo, std::less<>> side_panel_factories_;
  std::map<std::string, std::vector<std::weak_ptr<SidePanelHandle>>, std::less<>> side_panel_handles_;
  std::optional<huxerui::pluginkit::ExtensionHandle<freeide::plugins::IconTheme>> icon_theme_;
};

void RegisterFilePluginContracts(huxerui::pluginkit::PluginManager& manager);
void ValidateFilePlugin(const huxerui::pluginkit::PackageInfo& package);
huxerui::pluginkit::PackageInfo InspectFilePlugin(const huxerui::File& directory);
huxerui::Task<huxerui::pluginkit::UpgradeStatus> CommitFilePlugin(
    std::shared_ptr<huxerui::pluginkit::PluginManager> manager, huxerui::File directory, std::string digest,
    std::optional<std::string> installed_digest);

} // namespace folio
#endif
