#include "fpk_archive.h"

#include <miniz.h>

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
} // namespace

int main(int argc, char** argv) {
  try {
    TempDirectory temp;
    CheckValidPackage(temp.root);
    CheckInvalidPackages(temp.root);
    for (int i = 1; i < argc; ++i) {
      std::ifstream input(argv[i], std::ios::binary);
      Check(static_cast<bool>(input), "smoke-test archive missing");
      const auto archive = Archive::Read(Bytes(std::istreambuf_iterator<char>(input), {}));
      const auto stage = archive.Extract(temp.root);
      Check(ReadFile(stage.Path() / "plugin.json") == archive.Manifest(), "smoke-test manifest mismatch");
    }
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
