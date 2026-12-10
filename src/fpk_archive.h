#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace folio::fpk {

inline constexpr std::size_t kMaxArchiveBytes = 128 * 1024 * 1024;

struct Progress {
  std::string_view path;
  std::size_t files_done;
  std::size_t files_total;
  std::uint64_t bytes_done;
  std::uint64_t bytes_total;
};

// Called synchronously on the extracting thread. Copy path if retaining it.
using ProgressCallback = std::function<void(const Progress&)>;

class StagedPackage {
public:
  StagedPackage(StagedPackage&& other) noexcept;
  StagedPackage& operator=(StagedPackage&&) = delete;
  StagedPackage(const StagedPackage&) = delete;
  StagedPackage& operator=(const StagedPackage&) = delete;
  ~StagedPackage();

  const std::filesystem::path& Path() const { return path_; }

private:
  friend class Archive;
  explicit StagedPackage(std::filesystem::path path) noexcept;
  std::filesystem::path path_;
};

class Archive {
public:
  // Takes ownership of the exact ZIP bytes to be used again after approval.
  // Validates ZIP safety and the schema-2 artifact catalog, inflating just the
  // bounded root manifest in memory. Legacy manifests remain opaque at Read.
  static Archive Read(std::vector<std::uint8_t> bytes);
  Archive(Archive&&) noexcept = default;
  Archive& operator=(Archive&&) = delete;
  Archive(const Archive&) = delete;
  Archive& operator=(const Archive&) = delete;

  const std::string& Manifest() const { return manifest_; }

  // Select exactly one target/ABI and return the schema-1 manifest used both
  // for approval and staging. Does not mutate the captured archive or touch disk.
  std::string ManifestForHost(std::string_view target, std::string_view cpp_abi) const;

  // private_parent must be an existing directory under the host's control.
  // The returned stage owns its contents and removes them when destroyed.
  StagedPackage Extract(const std::filesystem::path& private_parent, const ProgressCallback& progress = {}) const;
  StagedPackage ExtractForHost(const std::filesystem::path& private_parent, std::string_view target,
      std::string_view cpp_abi, const ProgressCallback& progress = {}) const;

private:
  Archive() = default;
  struct Artifact {
    std::string target;
    std::string cpp_abi;
    std::string module;
  };
  const Artifact& Select(std::string_view target, std::string_view cpp_abi) const;
  StagedPackage ExtractSelected(const std::filesystem::path& private_parent,
      const ProgressCallback& progress, const Artifact* artifact, const std::string* manifest) const;

  struct Entry {
    std::string name;
    std::uint64_t size;
    bool directory;
  };

  std::vector<std::uint8_t> bytes_;
  std::vector<Entry> entries_;
  std::string manifest_;
  std::string common_manifest_;
  std::vector<Artifact> artifacts_;
  bool multi_platform_ = false;
  std::size_t files_ = 0;
  std::uint64_t unpacked_bytes_ = 0;
};

} // namespace folio::fpk
