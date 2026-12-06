#include "fpk_archive.h"

#ifdef FREEIDE_HAS_PLUGINKIT
#include <miniz.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace folio::fpk {
namespace {
namespace fs = std::filesystem;
using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t kMaxEntries = 8192;
constexpr std::size_t kMaxCentralDirectoryBytes = 16 * 1024 * 1024;
// Match the manifest and module limits of the pinned PluginKit host.
constexpr std::size_t kMaxManifestBytes = 64 * 1024;
constexpr std::uint64_t kMaxModuleBytes = 64 * 1024 * 1024;
constexpr std::uint64_t kMaxFileBytes = 128 * 1024 * 1024;
constexpr std::uint64_t kMaxExtractedBytes = 384 * 1024 * 1024;
constexpr std::size_t kMaxPathBytes = 480;
constexpr std::size_t kMaxPathDepth = 24;

[[noreturn]] void Fail(std::string message) {
  throw std::runtime_error("Invalid .fpk package: " + std::move(message));
}

std::uint16_t Le16(Bytes data, std::size_t offset) {
  return static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
}

std::uint32_t Le32(Bytes data, std::size_t offset) {
  return Le16(data, offset) | (std::uint32_t{Le16(data, offset + 2)} << 16);
}

std::string_view AsString(Bytes bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

struct CentralDirectory {
  std::size_t offset;
  std::size_t size;
  std::size_t entries;
};

CentralDirectory ReadEndRecord(Bytes bytes) {
  // Preflight the ZIP32 end record before miniz allocates the central directory.
  // The .fpk limits fit within ZIP32. Split and self-extracting archives are unsupported.
  constexpr std::size_t record_size = 22;
  constexpr std::size_t max_comment_size = 65535;
  if (bytes.size() < record_size || Le32(bytes, 0) != 0x04034b50) Fail("expected a ZIP archive");
  const auto latest = bytes.size() - record_size;
  for (std::size_t comment = 0; comment <= std::min(latest, max_comment_size); ++comment) {
    const auto offset = latest - comment;
    if (Le32(bytes, offset) != 0x06054b50) continue;
    // miniz selects the same first signature, so reject ambiguous end records
    // before it can allocate based on a different directory.
    if (Le16(bytes, offset + 20) != comment) Fail("invalid ZIP end record");
    const auto end = bytes.subspan(offset, record_size);
    CentralDirectory directory{Le32(end, 16), Le32(end, 12), Le16(end, 10)};
    if ((offset >= 20 && Le32(bytes, offset - 20) == 0x07064b50) ||
        Le16(end, 4) != 0 || Le16(end, 6) != 0 || Le16(end, 8) != directory.entries ||
        directory.offset > offset || directory.size != offset - directory.offset) {
      Fail("unsupported ZIP layout");
    }
    if (directory.entries == 0 || directory.entries > kMaxEntries || directory.size > kMaxCentralDirectoryBytes) {
      Fail("ZIP entry count or directory size exceeds the limit");
    }
    return directory;
  }
  Fail("missing ZIP end record");
}

class ZipReader {
public:
  explicit ZipReader(Bytes bytes) {
    const auto directory = ReadEndRecord(bytes);
    if (!mz_zip_reader_init_mem(&zip_, bytes.data(), bytes.size(), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) {
      Fail(Error());
    }
    if (zip_.m_total_files != directory.entries || zip_.m_central_directory_file_ofs != directory.offset) {
      mz_zip_reader_end(&zip_);
      Fail("inconsistent ZIP directory");
    }
    directory_ = bytes.subspan(directory.offset, directory.size);
  }

  ZipReader(const ZipReader&) = delete;
  ZipReader& operator=(const ZipReader&) = delete;
  ~ZipReader() { mz_zip_reader_end(&zip_); }

  mz_zip_archive* Get() { return &zip_; }
  Bytes Directory() const { return directory_; }
  std::string Error() { return mz_zip_get_error_string(mz_zip_peek_last_error(&zip_)); }

private:
  mz_zip_archive zip_{};
  Bytes directory_;
};

bool ValidUtf8(std::string_view name) {
  for (std::size_t offset = 0; offset < name.size();) {
    const auto first = static_cast<unsigned char>(name[offset++]);
    if (first < 0x80) continue;
    const int tails = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
    if (first < 0xc2 || first > 0xf4 || static_cast<std::size_t>(tails) > name.size() - offset) return false;
    const auto second = static_cast<unsigned char>(name[offset]);
    if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
        (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return false;
    for (int n = 0; n < tails; ++n) {
      if ((static_cast<unsigned char>(name[offset++]) & 0xc0) != 0x80) return false;
    }
  }
  return true;
}

char LowerAscii(char value) {
  return 'A' <= value && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool WindowsDeviceName(std::string_view component) {
  auto stem = component.substr(0, component.find('.'));
  while (stem.ends_with(' ')) stem.remove_suffix(1);
  std::string lower;
  std::ranges::transform(stem, std::back_inserter(lower), LowerAscii);
  if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul" ||
      lower == "conin$" || lower == "conout$" || lower == "clock$") return true;
  if (!lower.starts_with("com") && !lower.starts_with("lpt")) return false;
  const auto digit = std::string_view(lower).substr(3);
  return (digit.size() == 1 && digit.front() >= '0' && digit.front() <= '9') ||
      digit == "\xc2\xb9" || digit == "\xc2\xb2" || digit == "\xc2\xb3";
}

void CheckPath(std::string_view name) {
  if (name.empty() || name.size() > kMaxPathBytes || !ValidUtf8(name) ||
      name.find_first_of("\\:<>\"|?*") != std::string_view::npos ||
      std::ranges::any_of(name, [](unsigned char value) { return value < 0x20 || value == 0x7f; })) {
    Fail("unsafe entry path");
  }
  std::size_t depth = 0;
  for (;;) {
    const auto slash = name.find('/');
    const auto component = name.substr(0, slash);
    if (component.empty() || component.size() > 255 || component.ends_with('.') || component.ends_with(' ') ||
        WindowsDeviceName(component) || ++depth > kMaxPathDepth) {
      Fail("unsafe entry path component");
    }
    if (slash == std::string_view::npos) break;
    name.remove_prefix(slash + 1);
  }
}

bool IsPluginModule(std::string_view path) {
  return path == "plugin.dll" || path == "plugin.so" || path == "plugin.dylib";
}

bool IsPackagePath(std::string_view path, bool directory) {
  // PluginKit hashes the manifest, selected native module and resources. The
  // package builders may also include a top-level license alongside the module.
  if (path == "resources") return directory;
  if (path.starts_with("resources/")) return true;
  return !directory && (path == "plugin.json" || IsPluginModule(path) || path == "LICENSE" ||
      path == "LICENSE.txt" || path == "LICENSE-Lib-PluginKit.txt");
}

fs::path NativePath(std::string_view name) {
  return fs::path(std::u8string(name.begin(), name.end()));
}

// Compare the spelling used by the host filesystem. Also reject ASCII case aliases
// on Android so the same portable package names work on Windows.
struct PathLess {
  bool operator()(const fs::path& left, const fs::path& right) const {
    const auto& a = left.native();
    const auto& b = right.native();
#ifdef _WIN32
    const auto order = CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE);
    if (!order) Fail("could not compare entry paths");
    return order == CSTR_LESS_THAN;
#else
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char lhs, char rhs) {
      return static_cast<unsigned char>(LowerAscii(lhs)) < static_cast<unsigned char>(LowerAscii(rhs));
    });
#endif
  }
};

struct PathType {
  bool directory;
  bool explicit_entry;
};

void RegisterPath(std::map<fs::path, PathType, PathLess>& paths, std::string_view name, bool directory) {
  for (std::size_t end = name.find('/');; end = name.find('/', end + 1)) {
    const bool leaf = end == std::string_view::npos;
    const auto path = NativePath(name.substr(0, end));
    const PathType type{!leaf || directory, leaf};
    auto [position, inserted] = paths.try_emplace(path, type);
    auto& existing = position->second;
    if (!inserted) {
      if (position->first.native() != path.native() || existing.directory != type.directory ||
          (leaf && existing.explicit_entry)) {
        Fail("duplicate or conflicting entry path: " + std::string(name));
      }
      existing.explicit_entry |= leaf;
    }
    if (paths.size() > kMaxEntries) Fail("too many files and directories");
    if (leaf) break;
  }
}

void CheckExtraFields(Bytes extra, std::string_view name) {
  while (!extra.empty()) {
    if (extra.size() < 4) Fail("truncated ZIP extra field");
    const auto id = Le16(extra, 0);
    const auto size = Le16(extra, 2);
    extra = extra.subspan(4);
    if (size > extra.size()) Fail("truncated ZIP extra field");
    // PKWARE and ASi Unix fields can encode link targets independently of the ZIP mode.
    if (id == 0x0001 || id == 0x756e || (id == 0x000d && size > 12)) Fail("unsupported ZIP extra field");
    if (id == 0x7075 && (size < 5 || extra[0] != 1 || AsString(extra.subspan(5, size - 5)) != name)) {
      Fail("ambiguous Unicode entry name");
    }
    extra = extra.subspan(size);
  }
}

struct LocalRecord {
  std::size_t begin;
  std::size_t end;
};

LocalRecord CheckLocalRecord(Bytes local_area, const mz_zip_archive_file_stat& stat, std::string_view name) {
  constexpr std::size_t header_size = 30;
  if (stat.m_local_header_ofs > local_area.size()) Fail("invalid local ZIP header offset");
  auto local = local_area.subspan(static_cast<std::size_t>(stat.m_local_header_ofs));
  if (local.size() < header_size || Le32(local, 0) != 0x04034b50 || Le16(local, 6) != stat.m_bit_flag ||
      Le16(local, 8) != stat.m_method || Le16(local, 26) != name.size()) {
    Fail("inconsistent local ZIP header");
  }
  const auto extra_size = Le16(local, 28);
  const auto data_offset = header_size + name.size() + extra_size;
  if (data_offset > local.size() || stat.m_comp_size > local.size() - data_offset ||
      AsString(local.subspan(header_size, name.size())) != name) {
    Fail("invalid local ZIP name or payload range");
  }
  CheckExtraFields(local.subspan(header_size + name.size(), extra_size), name);

  auto end = data_offset + static_cast<std::size_t>(stat.m_comp_size);
  const bool descriptor = (stat.m_bit_flag & 8) != 0;
  const auto matches = [descriptor](std::uint64_t field, std::uint64_t expected) {
    return field == expected || (descriptor && field == 0);
  };
  if (!matches(Le32(local, 14), stat.m_crc32) || !matches(Le32(local, 18), stat.m_comp_size) ||
      !matches(Le32(local, 22), stat.m_uncomp_size)) {
    Fail("inconsistent local ZIP sizes or CRC");
  }
  if (descriptor) {
    const auto tail = local.subspan(end);
    const auto valid = [&](std::size_t start) {
      return tail.size() >= start + 12 && Le32(tail, start) == stat.m_crc32 &&
          Le32(tail, start + 4) == stat.m_comp_size && Le32(tail, start + 8) == stat.m_uncomp_size;
    };
    if (tail.size() >= 16 && Le32(tail, 0) == 0x08074b50 && valid(4)) end += 16;
    else if (valid(0)) end += 12;
    else Fail("invalid ZIP data descriptor");
  }
  const auto begin = static_cast<std::size_t>(stat.m_local_header_ofs);
  return {begin, begin + end};
}

fs::path CreateStage(const fs::path& parent) {
  if (parent.empty()) throw std::runtime_error("Missing private plugin staging directory.");
  const auto status = fs::symlink_status(parent);
  if (!fs::is_directory(status)) throw std::runtime_error("Invalid private plugin staging directory.");
#ifdef _WIN32
  const auto attributes = GetFileAttributesW(parent.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
    throw std::runtime_error("Invalid private plugin staging directory.");
  }
  // Inherit the private parent's ACL and create the directory exclusively.
  std::random_device random;
  for (int attempt = 0; attempt < 16; ++attempt) {
    auto path = parent / (L"fpk-" + std::to_wstring(random()) + L"-" + std::to_wstring(random()));
    if (fs::create_directory(path)) return path;
  }
#else
  auto path = (parent / "fpk-XXXXXX").native();
  // mkdtemp makes the directory exclusively with owner-only permissions.
  if (mkdtemp(path.data())) return path;
#endif
  throw std::runtime_error("Could not create private plugin staging directory.");
}

std::FILE* CreateFileExclusive(const fs::path& path) {
#ifdef _WIN32
  std::FILE* file = nullptr;
  return _wfopen_s(&file, path.c_str(), L"wbx") == 0 ? file : nullptr;
#else
  return std::fopen(path.c_str(), "wbx");
#endif
}

struct CloseFile {
  void operator()(std::FILE* file) const noexcept { std::fclose(file); }
};

struct Output {
  std::FILE* file;
  Progress& progress;
  const ProgressCallback& callback;
  std::uint64_t size;
  std::uint64_t written = 0;
  std::exception_ptr error{};
};

std::size_t WriteEntry(void* opaque, mz_uint64 offset, const void* contents, std::size_t count) noexcept {
  auto& output = *static_cast<Output*>(opaque);
  try {
    if (offset != output.written || count > output.size - output.written) Fail("entry exceeds its declared size");
    const auto* data = static_cast<const char*>(contents);
    // A stored entry can be delivered as one large buffer by miniz.
    for (std::size_t left = count; left;) {
      const auto chunk = std::min<std::size_t>(left, 128 * 1024);
      if (std::fwrite(data, 1, chunk, output.file) != chunk) throw std::runtime_error("Could not write staged plugin file.");
      output.written += chunk;
      output.progress.bytes_done += chunk;
      if (output.callback) output.callback(output.progress);
      data += chunk;
      left -= chunk;
    }
    return count;
  } catch (...) {
    output.error = std::current_exception();
    return 0;
  }
}

} // namespace

StagedPackage::StagedPackage(fs::path path) noexcept : path_(std::move(path)) {}
StagedPackage::StagedPackage(StagedPackage&& other) noexcept : path_(std::exchange(other.path_, {})) {}
StagedPackage::~StagedPackage() {
  if (!path_.empty()) {
    std::error_code ignored;
    fs::remove_all(path_, ignored);
  }
}

Archive Archive::Read(std::vector<std::uint8_t> bytes) {
  if (bytes.size() > kMaxArchiveBytes) Fail("ZIP exceeds the compressed size limit");
  Archive archive;
  archive.bytes_ = std::move(bytes);
  const Bytes snapshot = archive.bytes_;
  ZipReader reader(snapshot);
  auto* zip = reader.Get();
  const auto central = reader.Directory();
  const auto local_area = snapshot.first(static_cast<std::size_t>(zip->m_central_directory_file_ofs));
  std::map<fs::path, PathType, PathLess> paths;
  std::vector<LocalRecord> records;
  std::size_t central_end = 0;
  std::optional<mz_uint> manifest;
  archive.entries_.reserve(zip->m_total_files);
  records.reserve(zip->m_total_files);
  for (mz_uint index = 0; index < zip->m_total_files; ++index) {
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(zip, index, &stat)) Fail(reader.Error());
    constexpr std::size_t header_size = 46;
    if (stat.m_central_dir_ofs != central_end || central.size() - central_end < header_size) {
      Fail("invalid central ZIP entry");
    }
    const auto header = central.subspan(central_end);
    const auto length = Le16(header, 28);
    const auto extra = Le16(header, 30);
    const auto comment = Le16(header, 32);
    const auto record_size = header_size + length + extra + comment;
    if (record_size > header.size() || Le16(header, 34) != 0) Fail("invalid central ZIP entry");
    central_end += record_size;
    const auto name = AsString(header.subspan(header_size, length));
    CheckExtraFields(header.subspan(header_size + length, extra), name);
    const bool directory = stat.m_is_directory != 0;
    const auto mode = (stat.m_external_attr >> 16) & 0170000;
    // DOS volume labels, devices and reparse points and Unix special files are forbidden.
    constexpr unsigned unsupported_attributes = 0x0008 | 0x0040 | 0x0400;
    constexpr unsigned supported_flags = 0x0006 | 0x0008 | 0x0800;
    if (!stat.m_is_supported || (stat.m_bit_flag & ~supported_flags) ||
        (stat.m_external_attr & unsupported_attributes) ||
        (mode != 0 && mode != (directory ? 0040000 : 0100000)) ||
        (directory && (stat.m_method != 0 || stat.m_comp_size != 0 || stat.m_uncomp_size != 0)) ||
        (!stat.m_comp_size && (stat.m_method != 0 || stat.m_crc32 != 0))) {
      Fail("unsupported entry type, flags, or compression");
    }
    const auto path = name.ends_with('/') ? name.substr(0, name.size() - 1) : name;
    CheckPath(path);
    RegisterPath(paths, path, directory);
    if (!IsPackagePath(path, directory)) Fail("unexpected plugin entry: " + std::string(path));
    const auto file_limit = IsPluginModule(path) ? kMaxModuleBytes : kMaxFileBytes;
    if (stat.m_uncomp_size > file_limit || stat.m_uncomp_size > kMaxExtractedBytes - archive.unpacked_bytes_) {
      Fail("uncompressed size exceeds the limit");
    }
    if (!directory) {
      archive.unpacked_bytes_ += stat.m_uncomp_size;
      ++archive.files_;
      if (path == "plugin.json") {
        if (stat.m_uncomp_size == 0 || stat.m_uncomp_size > kMaxManifestBytes) Fail("invalid plugin.json size");
        manifest = index;
      }
    }
    archive.entries_.push_back({std::string(path), stat.m_uncomp_size, directory});
    records.push_back(CheckLocalRecord(local_area, stat, name));
  }
  if (central_end != central.size()) Fail("unexpected central ZIP records");
  std::ranges::sort(records, {}, &LocalRecord::begin);
  std::size_t local_end = 0;
  for (const auto& record : records) {
    if (record.begin != local_end) Fail("overlapping or unlisted local ZIP entries");
    local_end = record.end;
  }
  if (local_end != local_area.size()) Fail("unexpected local ZIP data");
  if (!manifest) Fail("missing root plugin.json");
  archive.manifest_.resize(static_cast<std::size_t>(archive.entries_[*manifest].size));
  if (!mz_zip_reader_extract_to_mem(zip, *manifest, archive.manifest_.data(), archive.manifest_.size(), 0)) {
    Fail("could not read plugin.json: " + reader.Error());
  }
  return archive;
}

StagedPackage Archive::Extract(const fs::path& private_parent, const ProgressCallback& callback) const {
  ZipReader reader(bytes_);
  StagedPackage stage(CreateStage(private_parent));
  std::map<fs::path, PathType, PathLess> paths;
  for (const auto& entry : entries_) RegisterPath(paths, entry.name, entry.directory);
  for (const auto& [path, type] : paths) {
    // Parents sort before children. Exclusive creation rejects aliases that the
    // filesystem can resolve independently of its case comparison (e.g. DOS 8.3).
    if (type.directory && !fs::create_directory(stage.Path() / path)) {
      Fail("conflicting staged directory");
    }
  }
  Progress progress{.path = {}, .files_done = 0, .files_total = files_, .bytes_done = 0, .bytes_total = unpacked_bytes_};
  for (mz_uint index = 0; index < entries_.size(); ++index) {
    const auto& entry = entries_[index];
    if (entry.directory) continue;
    progress.path = entry.name;
    if (callback) callback(progress);
    std::unique_ptr<std::FILE, CloseFile> file(CreateFileExclusive(stage.Path() / NativePath(entry.name)));
    if (!file) throw std::runtime_error("Could not create staged plugin file: " + entry.name);
    Output output{file.get(), progress, callback, entry.size};
    const bool ok = mz_zip_reader_extract_to_callback(reader.Get(), index, WriteEntry, &output, 0) != 0;
    if (output.error) std::rethrow_exception(output.error);
    if (!ok || output.written != entry.size) Fail("could not extract " + entry.name + ": " + reader.Error());
    if (std::fclose(file.release()) != 0) throw std::runtime_error("Could not close staged plugin file: " + entry.name);
    ++progress.files_done;
    if (callback) callback(progress);
  }
  return stage;
}

} // namespace folio::fpk
#endif
