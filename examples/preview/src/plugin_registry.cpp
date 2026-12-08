#include "plugin_registry.h"

#ifdef FREEIDE_HAS_PLUGINKIT
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>

#include <huxerui/app.h>
#include <huxerui/http.h>
#include <huxerui/pluginkit/plugin.h>
#include <nlohmann/json.hpp>

#include <freeide_contract_identity.h>
#include "digest.h" // Pinned PluginKit platform hash implementation.
#include "fpk_archive.h"

namespace folio {
namespace {
using namespace huxerui;
using Json = nlohmann::json;
constexpr std::size_t max_index_bytes = 1024 * 1024;
constexpr auto index_url = "https://free-ide.github.io/FreeIDE/plugins.json";

bool IsHttps(std::string_view url) {
  if (!url.starts_with("https://") || url.size() > 2048 || url.find_first_of("#\\") != url.npos ||
      std::ranges::any_of(url, [](unsigned char c) { return c < 0x21 || c >= 0x7f; })) return false;
  url.remove_prefix(8);
  const auto authority = url.substr(0, url.find_first_of("/?"));
  return !authority.empty() && authority.find_first_of("@%") == authority.npos;
}

using VersionParts = std::array<std::string_view, 3>;

VersionParts Version(std::string_view value) {
  if (value.size() > 128) throw std::runtime_error("Invalid plugin registry version");
  VersionParts parts;
  for (auto& part : parts) {
    const auto dot = value.find('.');
    part = value.substr(0, dot);
    if (part.empty() || (part.size() > 1 && part.front() == '0') ||
        !std::ranges::all_of(part, [](char c) { return c >= '0' && c <= '9'; })) {
      throw std::runtime_error("Invalid plugin registry version");
    }
    if ((dot == value.npos) != (&part == &parts.back())) throw std::runtime_error("Invalid plugin registry version");
    if (dot != value.npos) value.remove_prefix(dot + 1);
  }
  return parts;
}

bool Newer(std::string_view left, std::string_view right) {
  const auto a = Version(left);
  const auto b = Version(right);
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].size() != b[i].size()) return a[i].size() > b[i].size();
    if (a[i] != b[i]) return a[i] > b[i];
  }
  return false;
}

const std::string& Field(const Json& item, std::string_view key, std::size_t limit) {
  const auto& value = item.at(key).get_ref<const std::string&>();
  if (value.empty() || value.size() > limit ||
      std::ranges::any_of(value, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) {
    throw std::runtime_error("Invalid plugin registry field: " + std::string(key));
  }
  return value;
}

Task<std::vector<std::uint8_t>> FetchBytes(std::string url, std::size_t limit) {
  if (!IsHttps(url)) throw std::runtime_error("Invalid HTTPS plugin registry URL");
  const auto client = UseService<HttpClient>();
  HttpRequest request{.url = std::move(url)};
  auto opened = co_await client->SendStreamAsync(std::move(request));
  if (!opened.Succeeded()) throw std::runtime_error(opened.Error().message);
  auto response = std::move(opened).Value();
  if (!IsHttps(response.Url())) throw std::runtime_error("Plugin registry redirected to an invalid HTTPS URL");
  if (response.StatusCode() != 200) {
    throw std::runtime_error("Plugin registry HTTP status " + std::to_string(response.StatusCode()));
  }
  std::vector<std::uint8_t> bytes;
  for (;;) {
    auto chunk = co_await response.Body().ReadAsync(64 * 1024);
    if (!chunk.Succeeded()) throw std::runtime_error(chunk.Error().message);
    const auto& data = chunk.Value();
    if (data.empty()) break;
    if (data.size() > limit - bytes.size()) throw std::runtime_error("Plugin registry response exceeds its size limit");
    const auto* first = reinterpret_cast<const std::uint8_t*>(data.data());
    bytes.insert(bytes.end(), first, first + data.size());
  }
  co_return bytes;
}

std::vector<RegistryPlugin> ParseRegistry(const std::vector<std::uint8_t>& bytes) {
  const auto index = Json::parse(bytes);
  const auto& releases = index.at("plugins");
  if (index.at("schema_version") != 1 || !releases.is_array() || releases.size() > 512) {
    throw std::runtime_error("Unsupported plugin registry index");
  }
  std::set<std::pair<std::string, std::string>> seen;
  std::map<std::string, RegistryPlugin> latest;
  for (const auto& release : releases) {
    const auto& id = Field(release, "id", 128);
    const auto& version = Field(release, "version", 128);
    const auto& description = Field(release, "description", 8192);
    const auto& author = Field(release, "author", 512);
    const auto& repository = Field(release, "repository", 2048);
    Version(version);
    if (!freeide::plugins::detail::IsIdentity(id) || !IsHttps(repository) || !seen.emplace(id, version).second) {
      throw std::runtime_error("Invalid or duplicate plugin registry release");
    }
    const auto& artifacts = release.at("artifacts");
    if (!artifacts.is_array() || artifacts.empty() || artifacts.size() > 64) {
      throw std::runtime_error("Invalid plugin registry artifact list");
    }
    std::set<std::tuple<std::string, std::string, std::string>> artifact_keys;
    for (const auto& artifact : artifacts) {
      const auto& target = Field(artifact, "target", 64);
      const auto& abi = Field(artifact, "cpp_abi", 512);
      const auto& host = Field(artifact, "host_version", 128);
      const auto& url = Field(artifact, "url", 2048);
      const auto& sha = Field(artifact, "sha256", 64);
      Version(host);
      if (!IsHttps(url) || !std::string_view(url).substr(0, url.find('?')).ends_with(".fpk") ||
          !pluginkit::detail::IsDigest(sha) || !artifact_keys.emplace(target, host, abi).second) {
        throw std::runtime_error("Invalid or duplicate plugin registry artifact");
      }
      if (target != FREEIDE_PLUGIN_TARGET || abi != pluginkit::detail::CppAbi || host != FREEIDE_PLUGIN_HOST_VERSION) {
        continue;
      }
      const auto old = latest.find(id);
      if (old == latest.end() || Newer(version, old->second.version)) {
        latest.insert_or_assign(id, RegistryPlugin{id, version, description, author, url, sha});
      }
    }
  }
  std::vector<RegistryPlugin> compatible;
  compatible.reserve(latest.size());
  for (auto& entry : latest) compatible.push_back(std::move(entry.second));
  return compatible;
}
} // namespace

bool IsNewerPluginVersion(std::string_view candidate, std::string_view installed) {
  try {
    return Newer(candidate, installed);
  } catch (const std::runtime_error&) {
    // Locally installed packages can use versions outside the registry's numeric format.
    return false;
  }
}

Task<std::vector<RegistryPlugin>> FetchPluginRegistry() {
  auto bytes = co_await FetchBytes(index_url, max_index_bytes);
  co_return co_await RunWorker(ParseRegistry, std::move(bytes));
}

Task<std::vector<std::uint8_t>> DownloadRegistryPlugin(RegistryPlugin plugin) {
  auto bytes = co_await FetchBytes(std::move(plugin.url), fpk::kMaxArchiveBytes);
  co_return co_await RunWorker([](std::vector<std::uint8_t> data, const std::string& digest) {
    if (pluginkit::detail::Sha256(std::as_bytes(std::span(data))) != digest) {
      throw std::runtime_error("Downloaded plugin SHA-256 does not match the registry");
    }
    return data;
  }, std::move(bytes), std::move(plugin.sha256));
}

} // namespace folio
#endif
