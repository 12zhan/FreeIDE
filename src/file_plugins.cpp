#include "file_plugins.h"

#ifdef FREEIDE_HAS_PLUGINKIT
#include <algorithm>
#include <chrono>
#include <set>
#include <stdexcept>

#include <freeide_file_handler.h>
#include <huxerui/text.h>
#include <nlohmann/json.hpp>

namespace folio {
namespace {
namespace hpk = huxerui::pluginkit;
using freeide::plugins::FileHandlers;
using freeide::plugins::IconThemes;
using freeide::plugins::SidePanelSide;
constexpr auto extension_release_timeout = std::chrono::seconds(2);
constexpr std::size_t max_preview_size = 8 * 1024 * 1024;

std::string LowerAscii(std::string_view value) {
  std::string result(value);
  for (auto& c : result) {
    if ('A' <= c && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return result;
}

FilePluginRule ReadRule(const hpk::ExtensionInfo& extension) {
  const auto metadata = nlohmann::json::parse(extension.metadata_json.value_or("{}"));
  FilePluginRule rule{extension, metadata.at("suffixes").get<std::vector<std::string>>(),
                      metadata.value("icon", "")};
  if (rule.suffixes.empty() || rule.suffixes.size() > 64) {
    throw std::invalid_argument("Declare between 1 and 64 file suffixes per handler.");
  }
  for (auto& suffix : rule.suffixes) {
    suffix = LowerAscii(suffix);
    if (suffix.size() < 2 || suffix.size() > 64 || suffix.front() != '.' ||
        suffix.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._-", 1) != std::string::npos) {
      throw std::invalid_argument("Invalid file suffix in plugin metadata: " + suffix);
    }
  }
  if (rule.icon != "" && rule.icon != "text" && rule.icon != "code" && rule.icon != "image" &&
      rule.icon != "archive" && rule.icon != "data") {
    throw std::invalid_argument("Unknown file icon category: " + rule.icon);
  }
  return rule;
}

SidePanelInfo ReadSidePanel(const hpk::ExtensionInfo& extension) {
  const auto metadata = nlohmann::json::parse(extension.metadata_json.value_or("{}"));
  const auto id = metadata.value("id", std::string{});
  const auto title = metadata.value("title", std::string{});
  const auto side = metadata.value("side", std::string{});
  const auto icon = metadata.value("icon", std::string{});
  if (!freeide::plugins::detail::IsIdentity(id)) {
    throw std::invalid_argument("A side panel needs a valid id containing lowercase ASCII letters, digits, '.', '_' or '-'.");
  }
  if (title.size() > 128 || title.find_first_not_of(' ') == std::string::npos ||
      std::ranges::any_of(title, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) {
    throw std::invalid_argument("A side panel needs a single-line title of at most 128 UTF-8 bytes.");
  }
  if (side != "left" && side != "right" && side != "bottom") {
    throw std::invalid_argument("A side panel must declare side 'left', 'right', or 'bottom'.");
  }
  if (!icon.empty() && !freeide::plugins::detail::IsIdentity(icon)) {
    throw std::invalid_argument("A side panel icon must be a valid icon name.");
  }
  auto position = SidePanelSide::Bottom;
  if (side == "left") position = SidePanelSide::Left;
  if (side == "right") position = SidePanelSide::Right;
  return {extension.PluginId() + ':' + id, title, position, icon};
}

#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
bool IsMetadataText(std::string_view text, std::size_t max_size) {
  return text.size() <= max_size && text.find_first_not_of(' ') != std::string_view::npos &&
      std::ranges::none_of(text, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

PluginSettingsPageInfo ReadSettingsPage(const hpk::ExtensionInfo& extension) {
  const auto metadata = nlohmann::json::parse(extension.metadata_json.value_or("{}"));
  const auto id = metadata.value("id", std::string{});
  const auto title = metadata.value("title", std::string{});
  auto keywords = metadata.value("keywords", std::vector<std::string>{});
  if (!freeide::plugins::detail::IsIdentity(id)) {
    throw std::invalid_argument("A settings page needs a valid id containing lowercase ASCII letters, digits, '.', '_' or '-'.");
  }
  if (!IsMetadataText(title, 128)) {
    throw std::invalid_argument("A settings page needs a single-line title of at most 128 UTF-8 bytes.");
  }
  if (keywords.size() > 32 || std::ranges::any_of(keywords, [](const auto& keyword) {
        return !IsMetadataText(keyword, 128);
      })) {
    throw std::invalid_argument("A settings page may declare at most 32 single-line search keywords of 1 to 128 UTF-8 bytes.");
  }
  return {extension.PluginId() + ':' + id, title, std::move(keywords)};
}
#endif

std::size_t MatchLength(const FilePluginRule& rule, std::string_view name) {
  std::size_t length = 0;
  for (const auto& suffix : rule.suffixes) {
    if (name.ends_with(suffix)) length = std::max(length, suffix.size());
  }
  return length;
}
} // namespace

FilePlugins::FilePlugins(const huxerui::File& profile, huxerui::TaskScope tasks)
    : manager(profile, std::nullopt, std::move(tasks)) {
  RegisterFilePluginContracts(manager);
}

void RegisterFilePluginContracts(hpk::PluginManager& manager) {
  // PluginKit calls this policy on private snapshots, including pending upgrades at startup.
  // Metadata validation is stateless and safe for overlapping background invocations.
  manager.SetPackageVerifier([](const hpk::PackageVerificationSource& source) -> hpk::PackageVerification {
    try {
      ValidateFilePlugin(source.package);
      return {.accepted = true, .message = {}};
    } catch (const std::exception& error) {
      return {.accepted = false, .message = error.what()};
    }
  });
  manager.RegisterExtensionPoint(FileHandlers);
  manager.RegisterExtensionPoint(IconThemes);
  manager.RegisterExtensionPoint(freeide::plugins::SidePanels);
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  manager.RegisterExtensionPoint(freeide::plugins::EditorExtensions);
  manager.RegisterExtensionPoint(freeide::plugins::SettingsPages);
#endif
}

void ValidateFilePlugin(const hpk::PackageInfo& package) {
  if (std::ranges::find(package.execution_modes, hpk::ExecutionMode::InProcess) == package.execution_modes.end() ||
      package.extensions.empty()) {
    throw std::invalid_argument("Choose a native FreeIDE plugin package.");
  }
  std::set<std::string> panel_ids;
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  std::set<std::string> settings_ids;
#endif
  for (const auto& extension : package.extensions) {
    if (extension.Point() == FileHandlers.id) {
      (void)ReadRule(extension);
    } else if (extension.Point() == freeide::plugins::SidePanels.id) {
      const auto panel = ReadSidePanel(extension);
      if (!panel_ids.insert(panel.id).second) {
        throw std::invalid_argument("Duplicate side panel id: " + panel.id);
      }
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
    } else if (extension.Point() == freeide::plugins::EditorExtensions.id) {
      // Editor extensions need no metadata; each factory creates one instance per editor mount.
    } else if (extension.Point() == freeide::plugins::SettingsPages.id) {
      const auto page = ReadSettingsPage(extension);
      if (!settings_ids.insert(page.id).second) {
        throw std::invalid_argument("Duplicate settings page id: " + page.id);
      }
#endif
    } else if (extension.Point() != IconThemes.id) {
      throw std::invalid_argument("Unsupported extension point: " + extension.Point());
    }
  }
}

huxerui::Task<void> FilePlugins::Initialize() {
  try {
    for (const auto& change : co_await manager.ApplyPendingChanges()) {
      if (change.error) startup_error = change.plugin_id + ": " + change.message;
    }
    Refresh();
  } catch (const std::exception& error) {
    startup_error = error.what();
  }
  ready = true;
}

huxerui::Task<hpk::PackageInspection> InspectFilePlugin(std::shared_ptr<hpk::PluginManager> manager,
                                                       huxerui::File source) {
  auto inspection = co_await manager->InspectPackage(std::move(source));
  ValidateFilePlugin(inspection.package);
  co_return inspection;
}

huxerui::Task<hpk::UpgradeStatus> CommitFilePlugin(std::shared_ptr<hpk::PluginManager> manager, huxerui::File source,
                                                hpk::PackageApproval approval,
                                                std::optional<std::string> installed_digest) {
  if (installed_digest) {
    hpk::UpgradeApproval upgrade{.expected_digest = std::move(*installed_digest), .replacement = std::move(approval)};
    co_return co_await manager->UpgradePackage(std::move(source), std::move(upgrade));
  }
  co_await manager->InstallPackage(std::move(source), std::move(approval), {.mode = hpk::ExecutionMode::InProcess});
  co_return hpk::UpgradeStatus::Applied;
}

huxerui::Task<hpk::UpgradeStatus> FilePlugins::Install(huxerui::File source, hpk::PackageApproval approval,
                                                      std::optional<std::string> installed_digest) {
  const auto owner = shared_from_this();
  if (installed_digest) {
    const auto installed = std::ranges::find_if(catalog_, [&](const auto& plugin) {
      return plugin.package.digest == *installed_digest;
    });
    if (installed == catalog_.end()) throw std::runtime_error("The installed plugin changed. Refresh before upgrading it.");
    const auto plugin_id = installed->package.id;
    co_await WaitForExtensions(plugin_id);
    ReleaseIconThemes();
  }
  hpk::UpgradeStatus result;
  try {
    result = co_await CommitFilePlugin(std::shared_ptr<hpk::PluginManager>(owner, &owner->manager),
                                      std::move(source), std::move(approval), std::move(installed_digest));
  } catch (...) {
    Refresh();
    throw;
  }
  Refresh();
  co_return result;
}

const std::vector<hpk::PluginInfo>& FilePlugins::Catalog() const {
  (void)revision.Get();
  return catalog_;
}

void FilePlugins::Refresh() {
  catalog_ = manager.ListPlugins();
  std::vector<FilePluginRule> rules;
  for (const auto& extension : manager.ListExtensions(FileHandlers)) {
    try {
      rules.push_back(ReadRule(extension));
    } catch (const std::exception& error) {
      startup_error = extension.PluginId() + ": " + error.what();
    }
  }
  std::ranges::stable_sort(rules, {}, [](const FilePluginRule& rule) { return rule.extension.PluginId(); });
  rules_ = std::move(rules);

  std::vector<SidePanelInfo> panels;
  decltype(side_panel_factories_) panel_factories;
  for (auto extension : manager.ListExtensions(freeide::plugins::SidePanels)) {
    try {
      auto panel = ReadSidePanel(extension);
      if (!panel_factories.try_emplace(panel.id, extension).second) {
        throw std::invalid_argument("Duplicate side panel id: " + panel.id);
      }
      panels.push_back(std::move(panel));
    } catch (const std::exception& error) {
      startup_error = extension.PluginId() + ": " + error.what();
    }
  }
  std::ranges::sort(panels, [](const SidePanelInfo& left, const SidePanelInfo& right) {
    if (left.side != right.side) return left.side < right.side;
    return left.id < right.id;
  });
  side_panels_ = std::move(panels);
  side_panel_factories_ = std::move(panel_factories);

#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  // ListExtensions returns enabled factories only. Keep catalog refresh lazy for desktop views.
  auto editors = manager.ListExtensions(freeide::plugins::EditorExtensions);
  std::ranges::stable_sort(editors, {}, [](const auto& extension) { return extension.PluginId(); });
  editor_factories_ = std::move(editors);

  std::vector<PluginSettingsPageInfo> pages;
  decltype(settings_page_factories_) page_factories;
  for (const auto& extension : manager.ListExtensions(freeide::plugins::SettingsPages)) {
    try {
      auto page = ReadSettingsPage(extension);
      if (!page_factories.try_emplace(page.id, extension).second) {
        throw std::invalid_argument("Duplicate settings page id: " + page.id);
      }
      pages.push_back(std::move(page));
    } catch (const std::exception& error) {
      startup_error = extension.PluginId() + ": " + error.what();
    }
  }
  std::ranges::sort(pages, {}, &PluginSettingsPageInfo::id);
  settings_pages_ = std::move(pages);
  settings_page_factories_ = std::move(page_factories);
#endif

  ReleaseIconThemes();
  for (const auto& theme : manager.ListExtensions(IconThemes)) {
    try {
      icon_theme_.emplace(manager.CreateExtension(IconThemes, theme));
      break;
    } catch (const std::exception& error) {
      startup_error = theme.PluginId() + ": " + error.what();
    }
  }
  revision = revision.Get() + 1;
}

std::string_view FilePlugins::Icon(std::string_view name) const {
  (void)revision.Get();
  const auto lower = LowerAscii(name);
  std::string_view icon;
  std::size_t longest = 0;
  for (const auto& rule : rules_) {
    if (rule.icon.empty()) continue;
    const auto length = MatchLength(rule, lower);
    if (length > longest) {
      longest = length;
      icon = rule.icon;
    }
  }
  return icon;
}

std::optional<huxerui::ImageAsset> FilePlugins::ThemedIcon(const freeide::plugins::IconRequest& request) {
  (void)revision.Get();
  if (!icon_theme_) return std::nullopt;
  try {
    return (*icon_theme_)->Resolve(request);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

const std::vector<SidePanelInfo>& FilePlugins::SidePanels() const {
  (void)revision.Get();
  return side_panels_;
}

bool FilePlugins::CanCreateExtensions() const {
  const auto work = package_work.Get();
  return ready.Get() && (work == PackageWork::Idle || work == PackageWork::Inspecting);
}

std::shared_ptr<SidePanelHandle> FilePlugins::CreateSidePanel(std::string_view id) {
  if (!CanCreateExtensions()) return {};
  const auto found = side_panel_factories_.find(id);
  if (found == side_panel_factories_.end()) return {};

  const auto& extension = found->second;
  auto& handles = extension_handles_[extension.PluginId()];
  std::erase_if(handles, [](const auto& handle) { return handle.expired(); });
  auto handle = std::make_shared<SidePanelHandle>(manager.CreateExtension(freeide::plugins::SidePanels, extension));
  handles.emplace_back(handle);
  return handle;
}

#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
const std::vector<PluginSettingsPageInfo>& FilePlugins::SettingsPages() const {
  (void)revision.Get();
  return settings_pages_;
}

std::vector<std::pair<std::string, std::shared_ptr<EditorHandle>>> FilePlugins::CreateEditorExtensions() {
  std::vector<std::pair<std::string, std::shared_ptr<EditorHandle>>> result;
  if (!CanCreateExtensions()) return result;
  for (const auto& extension : editor_factories_) {
    try {
      auto& handles = extension_handles_[extension.PluginId()];
      std::erase_if(handles, [](const auto& handle) { return handle.expired(); });
      auto handle = std::make_shared<EditorHandle>(manager.CreateExtension(freeide::plugins::EditorExtensions, extension));
      handles.emplace_back(handle);
      result.emplace_back(extension.PluginId(), std::move(handle));
    } catch (const std::exception& error) {
      startup_error = extension.PluginId() + ": " + error.what();
    }
  }
  return result;
}

std::shared_ptr<SettingsPageHandle> FilePlugins::CreateSettingsPage(std::string_view id) {
  if (!CanCreateExtensions()) return {};
  const auto found = settings_page_factories_.find(id);
  if (found == settings_page_factories_.end()) return {};
  const auto& extension = found->second;
  auto& handles = extension_handles_[extension.PluginId()];
  std::erase_if(handles, [](const auto& handle) { return handle.expired(); });
  auto handle = std::make_shared<SettingsPageHandle>(manager.CreateExtension(freeide::plugins::SettingsPages, extension));
  handles.emplace_back(handle);
  return handle;
}
#endif

huxerui::Task<void> FilePlugins::WaitForExtensions(std::string plugin_id) {
  const auto deadline = std::chrono::steady_clock::now() + extension_release_timeout;
  for (;;) {
    const auto found = extension_handles_.find(plugin_id);
    if (found == extension_handles_.end()) co_return;
    auto& handles = found->second;
    std::erase_if(handles, [](const auto& handle) { return handle.expired(); });
    if (handles.empty()) {
      extension_handles_.erase(found);
      co_return;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      throw std::runtime_error(plugin_id + ": timed out waiting for its extension views and editor handles to detach.");
    }
    // Let the UI reconcile and release its views before PluginKit stops the package.
    co_await huxerui::Delay(std::chrono::milliseconds(16));
  }
}

void FilePlugins::ReleaseIconThemes() {
  icon_theme_.reset();
}

huxerui::Task<void> FilePlugins::SetEnabled(std::string id, bool enabled) {
  if (!enabled) co_await WaitForExtensions(id);
  ReleaseIconThemes();
  try {
    co_await manager.SetEnabled(id, enabled);
  } catch (...) {
    Refresh();
    throw;
  }
  Refresh();
}

huxerui::Task<void> FilePlugins::Uninstall(std::string id, std::string digest) {
  co_await WaitForExtensions(id);
  ReleaseIconThemes();
  try {
    co_await manager.UninstallPackage(id, digest);
  } catch (...) {
    Refresh();
    throw;
  }
  Refresh();
}

huxerui::Task<std::optional<std::string>> FilePlugins::Open(FileSource source) {
  if (!ready.Get()) co_return std::nullopt;
  const auto name = source.Name();
  const auto lower = LowerAscii(name);
  if (std::ranges::none_of(rules_, [&](const auto& rule) { return MatchLength(rule, lower) != 0; })) {
    co_return std::nullopt;
  }
  const auto local = source.AsFile();
  auto input = source.Reference() ? co_await source.Reference()->OpenReadAsync() : co_await local->OpenReadAsync();
  if (!input.Succeeded()) throw std::runtime_error(input.Error().message);
  std::string bytes;
  for (;;) {
    auto chunk = co_await input.Value().ReadAsync(64 * 1024);
    if (!chunk.Succeeded()) throw std::runtime_error(chunk.Error().message);
    if (chunk.Value().empty()) break;
    if (chunk.Value().size() > max_preview_size - bytes.size()) co_return std::nullopt;
    bytes.append(reinterpret_cast<const char*>(chunk.Value().data()), chunk.Value().size());
  }
  // Wait without taking PluginKit's catalog lock while the installer holds it on a worker.
  while (package_work.Get() == PackageWork::Installing || package_work.Get() == PackageWork::Changing) {
    co_await huxerui::Delay(std::chrono::milliseconds(20));
  }
  // Read the live catalog after I/O so an intervening disable or uninstall takes effect.
  std::vector<std::pair<std::size_t, hpk::ExtensionInfo>> candidates;
  for (const auto& rule : rules_) {
    if (const auto length = MatchLength(rule, lower)) candidates.emplace_back(length, rule.extension);
  }
  std::ranges::stable_sort(candidates, std::greater{}, &decltype(candidates)::value_type::first);
  for (const auto& [length, candidate] : candidates) {
    try {
      auto handler = manager.CreateExtension(FileHandlers, candidate);
      auto text = handler->OpenText(name, bytes);
      if (!text) continue;
      if (text->size() > max_preview_size || text->find('\0') != std::string::npos) {
        throw std::runtime_error("Invalid plugin preview content.");
      }
      (void)huxerui::AttributedText(*text);
      co_return text;
    } catch (const std::exception& error) {
      throw std::runtime_error(candidate.PluginId() + ": " + error.what());
    }
  }
  co_return std::nullopt;
}
} // namespace folio
#endif
