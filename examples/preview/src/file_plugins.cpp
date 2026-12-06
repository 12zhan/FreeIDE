#include "file_plugins.h"

#ifdef FREEIDE_HAS_PLUGINKIT
#include <algorithm>
#include <stdexcept>

#include <freeide_file_handler.h>
#include <huxerui/text.h>
#include <nlohmann/json.hpp>

namespace folio {
namespace {
namespace hpk = huxerui::pluginkit;
using freeide::plugins::FileHandlers;
using freeide::plugins::IconThemes;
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
  manager.RegisterExtensionPoint(FileHandlers);
  manager.RegisterExtensionPoint(IconThemes);
}

void ValidateFilePlugin(const hpk::PackageInfo& package) {
  if (std::ranges::find(package.execution_modes, hpk::ExecutionMode::InProcess) == package.execution_modes.end() ||
      package.extensions.empty()) {
    throw std::invalid_argument("Choose a native FreeIDE plugin package.");
  }
  for (const auto& extension : package.extensions) {
    if (extension.Point() == FileHandlers.id) {
      (void)ReadRule(extension);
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

huxerui::Task<void> FilePlugins::Install(huxerui::File directory, std::string digest) {
  // This synchronous PluginKit operation only inspects and commits package data. Keep the manager
  // alive and gate other manager operations while its catalog lock can be held by the worker.
  co_await huxerui::RunWorker([](std::shared_ptr<FilePlugins> owner, huxerui::File path, std::string approved) {
    owner->manager.InstallPackage(path, approved, {.mode = hpk::ExecutionMode::InProcess});
  }, shared_from_this(), std::move(directory), std::move(digest));
  Refresh();
}

const std::vector<hpk::PluginInfo>& FilePlugins::Catalog() const {
  (void)revision.Get();
  return catalog_;
}

void FilePlugins::Refresh() {
  catalog_ = manager.ListPlugins();
  std::vector<FilePluginRule> rules;
  for (const auto& extension : manager.ListExtensions(FileHandlers)) rules.push_back(ReadRule(extension));
  std::ranges::stable_sort(rules, {}, [](const FilePluginRule& rule) { return rule.extension.PluginId(); });
  rules_ = std::move(rules);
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

void FilePlugins::ReleaseIconThemes() {
  icon_theme_.reset();
}

huxerui::Task<void> FilePlugins::SetEnabled(std::string id, bool enabled) {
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
  while (package_work.Get() == PackageWork::Installing) {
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
