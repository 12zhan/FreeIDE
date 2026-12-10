#include "fpk_archive.h"

#include <miniz.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <utility>

namespace {
namespace fs = std::filesystem;
using folio::fpk::Archive;
using Bytes = std::vector<std::uint8_t>;

void Check(bool condition, std::string_view message) {
  if (!condition) throw std::runtime_error(std::string(message));
}

template <typename Func>
void Rejects(std::string_view message, Func&& run) {
  try {
    run();
  } catch (const std::runtime_error&) {
    return;
  }
  throw std::runtime_error("accepted " + std::string(message));
}

void U16(Bytes& bytes, std::uint16_t value) {
  for (int i = 0; i < 2; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

void U32(Bytes& bytes, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

struct Member {
  std::string name;
  std::string contents;
  std::uint32_t mode = 0100644;
  std::uint16_t flags = 0;
  std::uint16_t method = 0;
  std::string encoded;
};

Bytes Zip(std::vector<Member> entries) {
  Bytes archive, central;
  for (const auto& entry : entries) {
    const auto& encoded = entry.method == 0 ? entry.contents : entry.encoded;
    const auto crc = static_cast<std::uint32_t>(mz_crc32(0,
        reinterpret_cast<const unsigned char*>(entry.contents.data()), entry.contents.size()));
    const auto compressed = static_cast<std::uint32_t>(encoded.size());
    const auto size = static_cast<std::uint32_t>(entry.contents.size());
    const auto name_size = static_cast<std::uint16_t>(entry.name.size());
    const auto local_offset = static_cast<std::uint32_t>(archive.size());
    const bool descriptor = (entry.flags & 8) != 0;

    U32(archive, 0x04034b50);
    U16(archive, 20);
    U16(archive, entry.flags);
    U16(archive, entry.method);
    U32(archive, 0); // modification time and date
    U32(archive, descriptor ? 0 : crc);
    U32(archive, descriptor ? 0 : compressed);
    U32(archive, size); // Some ZIP writers retain this even with descriptors.
    U16(archive, name_size);
    U16(archive, 0); // extra length
    archive.insert(archive.end(), entry.name.begin(), entry.name.end());
    archive.insert(archive.end(), encoded.begin(), encoded.end());
    if (descriptor) {
      U32(archive, 0x08074b50);
      U32(archive, crc);
      U32(archive, compressed);
      U32(archive, size);
    }

    U32(central, 0x02014b50);
    U16(central, 0x0314); // Unix ZIP creator
    U16(central, 20);
    U16(central, entry.flags);
    U16(central, entry.method);
    U32(central, 0);
    U32(central, crc);
    U32(central, compressed);
    U32(central, size);
    U16(central, name_size);
    U16(central, 0); // extra length
    U16(central, 0); // comment length
    U16(central, 0); // disk
    U16(central, 0); // internal attributes
    U32(central, entry.mode << 16);
    U32(central, local_offset);
    central.insert(central.end(), entry.name.begin(), entry.name.end());
  }
  const auto directory_offset = static_cast<std::uint32_t>(archive.size());
  archive.insert(archive.end(), central.begin(), central.end());
  U32(archive, 0x06054b50);
  U32(archive, 0);
  U16(archive, static_cast<std::uint16_t>(entries.size()));
  U16(archive, static_cast<std::uint16_t>(entries.size()));
  U32(archive, static_cast<std::uint32_t>(central.size()));
  U32(archive, directory_offset);
  U16(archive, 0);
  return archive;
}

const Member manifest{"plugin.json", "{}"};

std::string ReadFile(const fs::path& file) {
  std::ifstream stream(file, std::ios::binary);
  Check(static_cast<bool>(stream), "extracted file missing");
  return {std::istreambuf_iterator<char>(stream), {}};
}

struct TempDirectory {
  fs::path root;
  TempDirectory() {
    const auto temp = fs::temp_directory_path();
    std::random_device random;
    for (int attempt = 0; attempt < 16; ++attempt) {
      auto candidate = temp / ("freeide-fpk-tests-" + std::to_string(random()));
      if (fs::create_directory(candidate)) {
        root = std::move(candidate);
        return;
      }
    }
    throw std::runtime_error("test temp directory creation failed");
  }
  ~TempDirectory() {
    std::error_code ignored;
    fs::remove_all(root, ignored);
  }
};

void CheckValidPackage(const fs::path& parent) {
  // Raw deflate for "hello", with a signed ZIP data descriptor.
  const Member packed{"resources/data.txt", "hello", 0100644, 8, 8, std::string("\xcb\x48\xcd\xc9\xc9\x07\x00", 7)};
  const auto archive = Archive::Read(Zip({manifest, packed, {"resources/", {}, 0040755},
      {"resources/empty.txt", {}}, {"plugin.dll", std::string(400000, 'x')}}));
  Check(archive.Manifest() == manifest.contents, "manifest preview mismatch");
  Check(fs::is_empty(parent), "preview touched disk");
  fs::path staging_path;
  {
    std::size_t files = 0;
    std::uint64_t bytes = 0;
    std::size_t calls = 0;
    auto stage = archive.Extract(parent, [&](const folio::fpk::Progress& current) {
      Check(current.files_total == 4 && current.bytes_total == 400007, "progress totals");
      Check(!current.path.empty() && current.files_done >= files && current.bytes_done >= bytes, "progress order");
      files = current.files_done;
      bytes = current.bytes_done;
      ++calls;
    });
    Check(files == 4 && bytes == 400007 && calls > 2 * files, "file and byte progress");
    staging_path = stage.Path();
    Check(staging_path.parent_path() == parent, "stage escaped its private parent");
#ifndef _WIN32
    constexpr auto other_access = fs::perms::group_all | fs::perms::others_all;
    Check((fs::status(staging_path).permissions() & other_access) == fs::perms::none, "stage is not private");
#endif
    Check(ReadFile(staging_path / "plugin.json") == archive.Manifest(), "preview changed before extraction");
    Check(ReadFile(staging_path / "resources/data.txt") == "hello", "deflated payload mismatch");
    Check(fs::file_size(staging_path / "resources/empty.txt") == 0, "empty file mismatch");
    Check(fs::file_size(staging_path / "plugin.dll") == 400000, "stored payload size mismatch");
    auto moved_stage = std::move(stage);
    Check(fs::exists(moved_stage.Path() / "plugin.json"), "stage move lost ownership");
  }
  Check(!fs::exists(staging_path), "stage was not cleaned after success");
  Rejects("refresh callback failure", [&] {
    (void)archive.Extract(parent, [](const auto& current) {
      if (current.bytes_done) throw std::runtime_error("cancel test extraction");
    });
  });
  Check(fs::is_empty(parent), "stage was not cleaned after callback failure");
}

void CheckInvalidPackages(const fs::path& parent) {
  for (const auto bad : {"../escape.txt", "/absolute", "A:/absolute", "a\\b", "a//b", "a/./b", "a/../b",
                         "a/con.txt", "bad. ", "a.txt:stream", "\xc0\x80", "plugin.json", "PLUGIN.JSON"}) {
    Rejects(bad, [&] { (void)Archive::Read(Zip({manifest, {bad, "x"}})); });
  }
  Rejects("embedded NUL", [] { (void)Archive::Read(Zip({manifest, {std::string("good\0bad", 8), "x"}})); });
  Rejects("file-directory collision", [] {
    (void)Archive::Read(Zip({manifest, {"resources/a/b", "x"}, {"resources/a", "x"}}));
  });
  Rejects("aliased parent directory", [] {
    (void)Archive::Read(Zip({manifest, {"resources/a/b", "x"}, {"resources/A/c", "x"}}));
  });
  Rejects("unexpected root file", [] { (void)Archive::Read(Zip({manifest, {"payload.txt", "data"}})); });
  Rejects("directory carrying a payload", [] {
    (void)Archive::Read(Zip({manifest, {"resources/", {}, 0040755, 0, 8, std::string("\x03\0", 2)}}));
  });
  Rejects("nested manifest", [] { (void)Archive::Read(Zip({{"package/plugin.json", "{}"}})); });
  Rejects("manifest directory", [] { (void)Archive::Read(Zip({{"plugin.json/", {}, 0040755}})); });
  Rejects("symlink", [] { (void)Archive::Read(Zip({manifest, {"link", "target", 0120777}})); });
  Rejects("device entry", [] { (void)Archive::Read(Zip({manifest, {"device", {}, 0020600}})); });
  Rejects("encrypted entry", [] { (void)Archive::Read(Zip({manifest, {"file", "data", 0100644, 1}})); });
  Rejects("unsupported compression", [] { (void)Archive::Read(Zip({manifest, {"z", "abc", 0100644, 0, 12, "xyz"}})); });
  Rejects("oversized manifest", [] { (void)Archive::Read(Zip({{"plugin.json", std::string(64 * 1024 + 1, 'x')}})); });
  Rejects("too many entries", [] { (void)Archive::Read(Zip(std::vector<Member>(8193, manifest))); });
  Rejects("ZIP end record missing", [] {
    auto bytes = Zip({manifest});
    bytes.pop_back();
    (void)Archive::Read(std::move(bytes));
  });
  Rejects("mismatching local manifest name", [] {
    auto bytes = Zip({manifest});
    bytes[30] = 'x';
    (void)Archive::Read(std::move(bytes));
  });
  Rejects("corrupt manifest contents", [] {
    auto bytes = Zip({manifest});
    bytes[30 + manifest.name.size()] = 'x';
    (void)Archive::Read(std::move(bytes));
  });

  auto corrupt = Zip({manifest, {"plugin.dll", "data"}});
  corrupt[30 + manifest.name.size() + manifest.contents.size() + 30 + std::string_view("plugin.dll").size()] = 'x';
  const auto archive = Archive::Read(std::move(corrupt));
  Check(archive.Manifest() == "{}" && fs::is_empty(parent), "preview read payload or wrote to disk");
  Rejects("corrupt payload", [&] { (void)archive.Extract(parent); });
  Check(fs::is_empty(parent), "stage was not cleaned after corrupt payload");
}
using Json = nlohmann::json;
constexpr std::string_view kWindows = "windows-x86_64-msvc";
constexpr std::string_view kLinux = "linux-aarch64-gnu";
constexpr std::string_view kAbi = "test-abi";

Json MultiManifest() {
  return {{"schema_version", 2}, {"id", "org.freeide.test"}, {"version", "1.0.0"},
      {"execution_modes", {"in_process", "worker_process"}},
      {"extensions", {{{"point", "org.freeide.test.extension"}, {"metadata", {{"label", "Shared"}}}}}},
      {"settings", {{{"key", "enabled"}, {"type", "boolean"}, {"title", "Enabled"}, {"default", true}}}},
      {"artifacts", {
          {{"target", kWindows}, {"cpp_abi", kAbi}, {"module", "modules/windows/abi/plugin.dll"}},
          {{"target", kLinux}, {"cpp_abi", kAbi}, {"module", "modules/linux/abi/plugin.so"}},
          {{"target", kLinux}, {"cpp_abi", "other-abi"}, {"module", "modules/linux/other/plugin.so"}},
          {{"target", "macos-arm64"}, {"cpp_abi", kAbi}, {"module", "modules/mac/plugin.dylib"}},
          {{"target", "android-arm64-v8a"}, {"cpp_abi", kAbi}, {"module", "modules/android/plugin.so"}}}}};
}

std::vector<Member> MultiMembers(const Json& root) {
  std::vector<Member> members{{"plugin.json", root.dump()}};
  for (const auto& artifact : root.at("artifacts")) members.push_back({artifact.at("module"), artifact.at("target")});
  members.push_back({"resources/raw/data.txt", "shared resources"});
  members.push_back({"resources/empty/", {}, 0040755});
  members.push_back({"LICENSE", "shared notice"});
  members.push_back({"LICENSE.txt", "other notice"});
  members.push_back({"LICENSE-Lib-PluginKit.txt", "upstream notice"});
  return members;
}

void CheckMultiPlatform(const fs::path& parent) {
  const auto source = MultiManifest();
  auto bytes = Zip(MultiMembers(source));
  const auto archive = Archive::Read(bytes);
  // Later changes to the caller's input cannot replace approved contents.
  std::ranges::fill(bytes, 0);
  Check(fs::is_empty(parent), "schema-2 preview touched disk");
  Check(Json::parse(archive.Manifest()) == source, "raw multi-platform manifest changed");
  Rejects("selector-free schema-2 extraction", [&] { (void)archive.Extract(parent); });
  for (const auto& artifact : source["artifacts"]) {
    const auto target = artifact["target"].get<std::string>();
    const auto abi = artifact["cpp_abi"].get<std::string>();
    const auto normalized_text = archive.ManifestForHost(target, abi);
    const auto normalized = Json::parse(normalized_text);
    auto expected = source;
    expected.erase("artifacts");
    expected["schema_version"] = 1;
    expected["target"] = target;
    expected["cpp_abi"] = abi;
    Check(normalized == expected, "selected manifest lost common metadata or selected identity");
    const auto module = fs::path(artifact["module"].get<std::string>()).filename();
    fs::path staged;
    {
      std::size_t done = 0;
      std::uint64_t bytes_done = 0;
      auto stage = archive.ExtractForHost(parent, target, abi, [&](const auto& progress) {
        Check(progress.files_total == 6, "selected progress includes unselected artifacts");
        Check(progress.files_done >= done && progress.bytes_done >= bytes_done, "selected progress order");
        Check(!progress.path.starts_with("modules/"), "selected progress reports unmapped module");
        done = progress.files_done;
        bytes_done = progress.bytes_done;
        if (done == progress.files_total) Check(bytes_done == progress.bytes_total, "selected byte total mismatch");
      });
      staged = stage.Path();
      Check(ReadFile(staged / "plugin.json") == normalized_text, "approval/staging manifest mismatch");
      Check(ReadFile(staged / module) == target, "selected module mapping mismatch");
      Check(!fs::exists(staged / "modules"), "unselected artifacts staged");
      for (const auto& other : {"plugin.dll", "plugin.so", "plugin.dylib"}) {
        if (module != other) Check(!fs::exists(staged / other), "unselected root module staged");
      }
      Check(ReadFile(staged / "resources/raw/data.txt") == "shared resources", "shared resource changed");
      Check(fs::is_directory(staged / "resources/empty"), "shared empty directory missing");
      Check(ReadFile(staged / "LICENSE") == "shared notice", "shared notice changed");
      Check(ReadFile(staged / "LICENSE.txt") == "other notice", "shared text notice changed");
      Check(ReadFile(staged / "LICENSE-Lib-PluginKit.txt") == "upstream notice", "upstream notice changed");
      Check(done == 6, "selected extraction incomplete");
    }
    Check(!fs::exists(staged), "selected stage survived RAII cleanup");
  }
  for (const auto& selector : std::vector<std::pair<std::string, std::string>>{
      {std::string(kLinux), "absent"}, {"linux-x86_64-gnu", std::string(kAbi)},
      {std::string(kWindows), "other-abi"}, {"unknown", std::string(kAbi)}, {std::string(kLinux), ""}}) {
    Rejects("unmatched selector preview", [&] { (void)archive.ManifestForHost(selector.first, selector.second); });
    Rejects("unmatched selector extraction", [&] { (void)archive.ExtractForHost(parent, selector.first, selector.second); });
  }
  // The full 64-artifact catalog remains bounded and selectors never default to
  // the first platform or ABI. Exercise the remaining pinned target names too.
  auto boundary = source;
  boundary.erase("settings");
  boundary["artifacts"] = Json::array();
  for (int i = 0; i < 64; ++i) boundary["artifacts"].push_back({{"target", kLinux},
      {"cpp_abi", "abi-" + std::to_string(i)}, {"module", "modules/a" + std::to_string(i) + "/plugin.so"}});
  const auto maximum = Archive::Read(Zip(MultiMembers(boundary)));
  const auto final = Json::parse(maximum.ManifestForHost(kLinux, "abi-63"));
  Check(final["cpp_abi"] == "abi-63" && !final.contains("settings"), "max catalog selection/optional settings");
  for (const auto target : {"macos-x86_64", "linux-x86_64-gnu", "android-x86_64"}) {
    auto single = boundary;
    single["artifacts"] = Json::array({{{"target", target}, {"cpp_abi", std::string(256, 'a')},
        {"module", std::string("modules/single/") + (std::string_view(target).starts_with("macos") ? "plugin.dylib" : "plugin.so")}}});
    const auto candidate = Archive::Read(Zip(MultiMembers(single)));
    Check(Json::parse(candidate.ManifestForHost(target, std::string(256, 'a')))["target"] == target,
        "known target or ABI boundary rejected");
  }
  Rejects("selected callback cancellation", [&] {
    (void)archive.ExtractForHost(parent, kLinux, kAbi, [](const auto& progress) {
      if (progress.bytes_done) throw std::runtime_error("cancel selected extraction");
    });
  });
  Check(fs::is_empty(parent), "selection rejection/cancellation leaked staging");

  auto legacy = source;
  legacy.erase("artifacts");
  legacy["schema_version"] = 1;
  legacy["target"] = kWindows;
  legacy["cpp_abi"] = kAbi;
  const auto legacy_archive = Archive::Read(Zip({{"plugin.json", legacy.dump()}, {"plugin.dll", "legacy"}}));
  Check(legacy_archive.ManifestForHost(kWindows, kAbi) == legacy_archive.Manifest(), "legacy preview bytes changed");
  {
    const auto stage = legacy_archive.ExtractForHost(parent, kWindows, kAbi);
    Check(ReadFile(stage.Path() / "plugin.dll") == "legacy", "legacy selected extraction failed");
  }
  Rejects("legacy target mismatch", [&] { (void)legacy_archive.ManifestForHost(kLinux, kAbi); });
  Rejects("legacy ABI mismatch", [&] { (void)legacy_archive.ExtractForHost(parent, kWindows, "other"); });
  const auto arbitrary = Archive::Read(Zip({manifest}));
  Rejects("legacy fixture has no selection identity", [&] { (void)arbitrary.ManifestForHost(kWindows, kAbi); });
  // Read/Extract have always treated legacy manifest contents as opaque.
  const auto opaque = Archive::Read(Zip({{"plugin.json", "not JSON"}}));
  const auto stage = opaque.Extract(parent);
  Check(ReadFile(stage.Path() / "plugin.json") == "not JSON", "opaque legacy compatibility changed");
}

void CheckHostileMultiPlatform(const fs::path& parent) {
  const auto reject_root = [](std::string_view label, const auto& modify) {
    auto root = MultiManifest();
    modify(root);
    Rejects(label, [&] { (void)Archive::Read(Zip(MultiMembers(root))); });
  };
  for (const auto key : {"target", "cpp_abi", "unknown", "provides"}) {
    reject_root(key, [&](auto& root) { root[key] = "forbidden"; });
  }
  reject_root("no artifacts", [](auto& root) { root["artifacts"] = Json::array(); });
  reject_root("too many artifacts", [](auto& root) {
    root["artifacts"] = Json::array();
    for (int i = 0; i < 65; ++i) root["artifacts"].push_back({{"target", kLinux}, {"cpp_abi", std::to_string(i)},
        {"module", "modules/abi" + std::to_string(i) + "/plugin.so"}});
  });
  reject_root("unknown target", [](auto& root) { root["artifacts"][0]["target"] = "windows-arm64-msvc"; });
  reject_root("wrong suffix", [](auto& root) { root["artifacts"][0]["module"] = "modules/windows/plugin.so"; });
  reject_root("no module subdirectory", [](auto& root) { root["artifacts"][0]["module"] = "modules/plugin.dll"; });
  reject_root("root module reference", [](auto& root) { root["artifacts"][0]["module"] = "plugin.dll"; });
  for (const auto path : {"modules/../plugin.dll", "modules/CON/plugin.dll", "modules/a./plugin.dll",
      "modules/a\\b/plugin.dll", "modules//plugin.dll", "/modules/windows/plugin.dll"}) {
    reject_root(path, [&](auto& root) { root["artifacts"][0]["module"] = path; });
  }
  reject_root("artifact override", [](auto& root) { root["artifacts"][0]["id"] = "override"; });
  reject_root("missing artifact field", [](auto& root) { root["artifacts"][0].erase("cpp_abi"); });
  reject_root("artifact type", [](auto& root) { root["artifacts"][0]["cpp_abi"] = 12; });
  reject_root("empty ABI", [](auto& root) { root["artifacts"][0]["cpp_abi"] = ""; });
  reject_root("oversized ABI", [](auto& root) { root["artifacts"][0]["cpp_abi"] = std::string(257, 'a'); });
  reject_root("control in ABI", [](auto& root) { root["artifacts"][0]["cpp_abi"] = "bad\nabi"; });
  reject_root("ambiguous selector", [](auto& root) {
    root["artifacts"][2]["target"] = kLinux;
    root["artifacts"][2]["cpp_abi"] = kAbi;
  });
  reject_root("invalid identity", [](auto& root) { root["id"] = "Invalid"; });
  reject_root("duplicate mode", [](auto& root) { root["execution_modes"] = {"in_process", "in_process"}; });
  reject_root("invalid extensions", [](auto& root) { root["extensions"][0]["extra"] = true; });
  reject_root("invalid settings", [](auto& root) { root["settings"] = Json::object(); });
  const auto reject_members = [](std::string_view label, const auto& modify) {
    auto members = MultiMembers(MultiManifest());
    modify(members);
    Rejects(label, [&] { (void)Archive::Read(Zip(members)); });
  };
  reject_members("missing module", [](auto& members) { members.erase(members.begin() + 1); });
  reject_members("empty module", [](auto& members) { members[1].contents.clear(); });
  reject_members("module directory", [](auto& members) { members[1].contents.clear(); members[1].name += '/'; members[1].mode = 0040755; });
  reject_members("symlink module", [](auto& members) { members[1].mode = 0120777; });
  reject_members("unlisted module", [](auto& members) { members.push_back({"modules/extra/plugin.so", "hidden"}); });
  reject_members("unlisted module directory", [](auto& members) { members.push_back({"modules/extra/", {}, 0040755}); });
  reject_members("root module in schema 2", [](auto& members) { members.push_back({"plugin.dll", "root"}); });
  reject_members("case-aliased modules", [](auto& members) { members.push_back({"modules/Windows/abi/plugin.dll", "alias"}); });
  reject_members("oversized module", [](auto& members) { members[1].contents.assign(64 * 1024 * 1024 + 1, 'x'); });
  reject_members("duplicate root key", [](auto& members) {
    members[0].contents.insert(1, "\"schema_version\":2,");
  });
  reject_members("duplicate key schema downgrade", [](auto& members) {
    members[0].contents.insert(members[0].contents.size() - 1, ",\"schema_version\":1");
  });
  reject_members("duplicate artifact key", [](auto& members) {
    const auto position = members[0].contents.find("\"cpp_abi\"");
    members[0].contents.insert(position, "\"cpp_abi\":\"overwritten\",");
  });
  reject_members("duplicate nested metadata key", [](auto& members) {
    const auto position = members[0].contents.find("\"label\"");
    members[0].contents.insert(position, "\"label\":\"overwritten\",");
  });
  reject_members("deep manifest", [](auto& members) {
    auto root = MultiManifest();
    Json nested = 0;
    for (int i = 0; i < 20; ++i) nested = Json{{"child", nested}};
    root["extensions"][0]["metadata"] = nested;
    members[0].contents = root.dump();
  });
  reject_members("malformed schema-2 JSON", [](auto& members) {
    members[0].contents = "{\"schema_version\":2,\"id\":NaN}";
  });
  auto root = MultiManifest();
  auto unique_members = MultiMembers(root);
  root["artifacts"][2]["module"] = root["artifacts"][1]["module"];
  unique_members[0].contents = root.dump();
  Rejects("duplicate module reference with unique ZIP paths", [&] { (void)Archive::Read(Zip(unique_members)); });
  Check(fs::is_empty(parent), "hostile package preview wrote files");
}
} // namespace

int main(int argc, char** argv) {
  try {
    TempDirectory temp;
    CheckValidPackage(temp.root);
    CheckInvalidPackages(temp.root);
    CheckMultiPlatform(temp.root);
    CheckHostileMultiPlatform(temp.root);
    for (int i = 1; i < argc; ++i) {
      std::ifstream input(argv[i], std::ios::binary);
      Check(static_cast<bool>(input), "smoke-test archive missing");
      const auto archive = Archive::Read(Bytes(std::istreambuf_iterator<char>(input), {}));
      const auto root = Json::parse(archive.Manifest());
      if (root.value("schema_version", 1) == 2) {
        for (const auto& artifact : root.at("artifacts")) {
          const auto target = artifact.at("target").get<std::string>();
          const auto abi = artifact.at("cpp_abi").get<std::string>();
          const auto selected = archive.ExtractForHost(temp.root, target, abi);
          Check(ReadFile(selected.Path() / "plugin.json") == archive.ManifestForHost(target, abi),
                "real multi-platform preview/staging mismatch");
          Check(!fs::exists(selected.Path() / "modules"), "real multi-platform staged unselected modules");
          Check(!ReadFile(selected.Path() / fs::path(artifact.at("module").get<std::string>()).filename()).empty(),
                "real selected module missing");
        }
      } else {
        const auto stage = archive.Extract(temp.root);
        Check(ReadFile(stage.Path() / "plugin.json") == archive.Manifest(), "smoke-test manifest mismatch");
      }
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
