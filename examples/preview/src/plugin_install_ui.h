#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/huxerui.h>

namespace folio {

struct PluginPackagePreview {
  std::string filename;
  std::string id;
  std::string version;
  std::string target;
  std::vector<std::string> extensions;
};

enum class PluginInstallPhase { Extracting, Validating, Installing, Installed, Failed };

struct PluginInstallStatus {
  std::string filename;
  PluginInstallPhase phase = PluginInstallPhase::Extracting;
  float progress = 0.0F;
  std::vector<std::string> log;
  bool operator==(const PluginInstallStatus&) const = default;
};

huxerui::View PluginInstallConfirmation(huxerui::DialogContext context, PluginPackagePreview package,
                                        std::function<void()> cancel, std::function<void()> install);
huxerui::View PluginInstallCard(const PluginInstallStatus& status);
huxerui::View InstalledPluginRow(std::string id, std::string version, bool enabled,
                                huxerui::View toggle, huxerui::View remove);

} // namespace folio
