#include "repository_source.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include <random>
#endif

namespace git_history {
namespace {

using namespace huxerui;
namespace fs = std::filesystem;

constexpr std::uint64_t kMiB = 1024 * 1024;
constexpr std::uint64_t kMaxSnapshotBytes = 1024 * kMiB;
constexpr std::uint64_t kMaxObjectBytes = 512 * kMiB;
constexpr std::uint64_t kMaxRefBytes = 8 * 1024;
constexpr std::uint64_t kMaxRefTableBytes = 32 * kMiB;
constexpr std::size_t kMaxEntries = 100'000;
constexpr std::size_t kMaxRefDepth = 24;
constexpr std::size_t kMaxRefPathBytes = 1024;
constexpr std::size_t kChunkBytes = 256 * 1024;

[[noreturn]] void Fail(std::string message) { throw std::runtime_error(std::move(message)); }

std::string AsciiLower(std::string_view name) {
  std::string result(name);
  for (char& c : result) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return result;
}

bool PortableRefName(std::string_view name) {
  if (name.empty() || name.size() > 255 || name.front() == '.' || name.back() == '.' || name.back() == ' ' ||
      name.find_first_of("/\\<>:\"|?* ~^[") != name.npos || name.find("..") != name.npos ||
      name.find("@{") != name.npos ||
      std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; })) {
    return false;
  }

  auto base = AsciiLower(name.substr(0, name.find('.')));
  if (base == "con" || base == "prn" || base == "aux" || base == "nul" || base == "conin$" || base == "conout$") {
    return false;
  }
  if (base.starts_with("com") || base.starts_with("lpt")) {
    const auto suffix = std::string_view(base).substr(3);
    if ((suffix.size() == 1 && suffix.front() >= '1' && suffix.front() <= '9') ||
        suffix == "\xC2\xB9" || suffix == "\xC2\xB2" || suffix == "\xC2\xB3") {
      return false;
    }
  }
  return true;
}

bool IsLowerHex(std::string_view name, std::size_t size) {
  return name.size() == size && std::ranges::all_of(name, [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  });
}

bool IsSafeLooseRef(std::string_view value) {
  const auto last = value.find_last_not_of(" \t\r\n\v\f");
  if (last == value.npos) return false;
  value = value.substr(0, last + 1);
  if (!value.starts_with("ref: ")) {
    if (IsLowerHex(value, 64)) Fail("SHA-256 repositories are unsupported by Git history snapshots");
    return IsLowerHex(AsciiLower(value), 40);
  }

  // libgit2 can pass subsequent symbolic targets directly to its file backend.
  // Require paths to remain in the staged refs tree before giving it the bytes.
  value.remove_prefix(5);
  if (value.size() > kMaxRefPathBytes || !value.starts_with("refs/")) return false;
  value.remove_prefix(5);
  for (std::size_t depth = 0; depth <= kMaxRefDepth; ++depth) {
    const auto slash = value.find('/');
    const auto name = value.substr(0, slash);
    if (!PortableRefName(name) || AsciiLower(name).ends_with(".lock")) return false;
    if (slash == value.npos) return true;
    value.remove_prefix(slash + 1);
  }
  return false;
}

struct Stage {
  fs::path::string_type path;
  bool owned = false;

  ~Stage() {
    if (!owned) return;
    try {
      std::error_code ignored;
      fs::remove_all(fs::path(path), ignored);
    } catch (...) {
      // Last-owner destruction can run on the UI thread or a cancelled worker task.
    }
  }
};

std::shared_ptr<Stage> CreateStage(const File& parent) {
  const auto utf8 = parent.Path();
  const fs::path path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
  std::error_code error;
  if (!fs::is_directory(fs::symlink_status(path, error))) {
    Fail("Git history temporary storage is unavailable");
  }

  auto stage = std::make_shared<Stage>();
#ifdef _WIN32
  std::random_device random;
  for (int attempt = 0; attempt < 16; ++attempt) {
    stage->path = (path / ("git-history-" + std::to_string(random()) + "-" + std::to_string(random()))).native();
    if (fs::create_directory(stage->path, error)) {
      stage->owned = true;
      return stage;
    }
    if (error && error != std::errc::file_exists) break;
  }
#else
  stage->path = (path / "git-history-XXXXXX").native();
  if (::mkdtemp(stage->path.data())) {
    stage->owned = true;
    return stage;
  }
#endif
  Fail("Could not create a temporary Git history snapshot");
}

using Entries = std::vector<FileReference>;

const FileReference* Find(const Entries& entries, std::string_view name) {
  const FileReference* match = nullptr;
  for (const auto& entry : entries) {
    if (entry.Name() != name) continue;
    if (match) Fail("The document provider listed duplicate Git metadata entries");
    match = &entry;
  }
  return match;
}

void CheckIo(const IoResult<void>& result, std::string_view operation) {
  if (!result.Succeeded()) Fail(std::string(operation) + ": " + result.Error().message);
}

// Each local operation retains the stage even if its waiting coroutine is cancelled.
// The stream is destroyed before the stage reference on the final owning thread.
struct StagedOutput {
  std::shared_ptr<Stage> stage;
  OutputStream stream;
};

class SnapshotWriter {
 public:
  explicit SnapshotWriter(std::shared_ptr<Stage> stage) : stage_(std::move(stage)) {}

  Task<Entries> List(const FileReference& directory) {
    auto entries = co_await directory.ListChildrenAsync();
    if (!entries.Succeeded()) Fail("Could not list the selected Git folder: " + entries.Error().message);
    if (entries.Value().size() > kMaxEntries - entries_seen_) Fail("The selected Git folder has too many entries");
    entries_seen_ += entries.Value().size();
    co_return std::move(entries.Value());
  }

  Task<void> MakeDirectory(const File& directory) {
    const auto created = co_await RunWorker([](const std::shared_ptr<Stage>&, const File& path) {
      return path.CreateDirectory();
    }, stage_, directory);
    if (!created) Fail("Could not create a directory in the Git history snapshot");
  }

  Task<void> WriteBareConfig(const File& destination) {
    const auto written = co_await RunWorker([](const std::shared_ptr<Stage>&, const File& path) {
      return path.WriteString("[core]\n\trepositoryformatversion = 0\n\tbare = true\n");
    }, stage_, destination);
    if (!written) Fail("Could not write the Git history snapshot configuration");
  }

  Task<void> CopyLooseRef(const FileReference& source, const File& destination) {
    const auto allowed = std::min(kMaxRefBytes, kMaxSnapshotBytes - bytes_written_);
    if (const auto size = source.Size(); size && *size > allowed) Fail("A loose Git reference exceeds the size limit");
    auto input = co_await source.OpenReadAsync();
    if (!input.Succeeded()) Fail("Could not open a loose Git reference: " + input.Error().message);
    std::string value;
    for (;;) {
      auto chunk = co_await input.Value().ReadAsync(static_cast<std::size_t>(allowed - value.size() + 1));
      if (!chunk.Succeeded()) Fail("Could not read a loose Git reference: " + chunk.Error().message);
      if (chunk.Value().empty()) break;
      if (chunk.Value().size() > allowed - value.size()) Fail("A loose Git reference exceeds the size limit");
      value.append(reinterpret_cast<const char*>(chunk.Value().data()), chunk.Value().size());
    }
    if (!IsSafeLooseRef(value)) Fail("Invalid or non-portable loose Git reference");
    const auto size = value.size();
    const auto written = co_await RunWorker([](const std::shared_ptr<Stage>&, const File& path, const std::string& data) {
      return path.WriteBytes(std::as_bytes(std::span(data)));
    }, stage_, destination, std::move(value));
    if (!written) Fail("Could not write a loose Git reference to the snapshot");
    bytes_written_ += size;
  }

  Task<void> Copy(const FileReference& source, const File& destination, std::uint64_t file_limit) {
    const auto allowed = std::min(file_limit, kMaxSnapshotBytes - bytes_written_);
    if (const auto size = source.Size(); size && *size > allowed) Fail("Git metadata exceeds the snapshot size limit");
    auto input = co_await source.OpenReadAsync();
    if (!input.Succeeded()) Fail("Could not open Git metadata: " + input.Error().message);
    auto output = co_await RunWorker([](std::shared_ptr<Stage> stage, const File& path) {
      auto stream = path.OpenWrite();
      if (!stream.Succeeded()) Fail("Could not open the Git history snapshot: " + stream.Error().message);
      return std::make_shared<StagedOutput>(StagedOutput{std::move(stage), std::move(stream.Value())});
    }, stage_, destination);

    std::uint64_t bytes_copied = 0;
    for (;;) {
      // Read one extra byte when close to the limit to distinguish overflow from EOF.
      const auto request = static_cast<std::size_t>(std::min<std::uint64_t>(kChunkBytes, allowed - bytes_copied + 1));
      auto chunk = co_await input.Value().ReadAsync(request);
      if (!chunk.Succeeded()) Fail("Could not read Git metadata: " + chunk.Error().message);
      const auto size = chunk.Value().size();
      if (size == 0) break;
      if (size > allowed - bytes_copied) Fail("Git metadata exceeds the snapshot size limit");
      auto written = co_await RunWorker([](const std::shared_ptr<StagedOutput>& output, const Bytes& bytes) {
        return output->stream.Write(bytes);
      }, output, std::move(chunk.Value()));
      CheckIo(written, "Could not write the Git history snapshot");
      bytes_copied += size;
    }
    auto closed = co_await RunWorker([](const std::shared_ptr<StagedOutput>& output) {
      return output->stream.Close();
    }, output);
    CheckIo(closed, "Could not close a file in the Git history snapshot");
    bytes_written_ += bytes_copied;
  }

  Task<void> CopyRefs(const FileReference& source, const File& destination, std::size_t depth, std::size_t path_bytes) {
    auto entries = co_await List(source);
    std::set<std::string> names;
    for (const auto& entry : entries) {
      const auto name = entry.Name();
      auto lower = AsciiLower(name);
      if (entry.Type() == FileType::File && lower.ends_with(".lock")) continue;
      if (!PortableRefName(name) || lower.ends_with(".lock") || !names.insert(std::move(lower)).second) {
        Fail("Git contains a non-portable or duplicate loose reference name");
      }
      const auto child_path_bytes = path_bytes + 1 + name.size();
      if (child_path_bytes > kMaxRefPathBytes) Fail("A loose Git reference path is too long");
      auto child = destination.Child(name);
      switch (entry.Type()) {
        case FileType::File:
          co_await CopyLooseRef(entry, child);
          break;
        case FileType::Directory:
          if (depth >= kMaxRefDepth) Fail("The Git references folder is nested too deeply");
          co_await MakeDirectory(child);
          co_await CopyRefs(entry, child, depth + 1, child_path_bytes);
          break;
        default:
          Fail("Unsupported entry type in the Git references folder");
      }
    }
  }

  Task<void> CopyObjects(const FileReference& source, const File& destination) {
    auto entries = co_await List(source);
    if (const auto* pack = Find(entries, "pack")) {
      if (pack->Type() != FileType::Directory) Fail("Invalid Git pack folder");
      auto target = destination.Child("pack");
      co_await MakeDirectory(target);
      co_await CopyPacks(*pack, target);
    }
    std::set<std::string> fanouts;
    for (const auto& entry : entries) {
      const auto prefix = entry.Name();
      if (!IsLowerHex(prefix, 2)) continue;
      if (entry.Type() != FileType::Directory || !fanouts.insert(prefix).second) {
        Fail("Invalid or duplicate loose Git object folder");
      }
      auto target = destination.Child(prefix);
      co_await MakeDirectory(target);
      auto files = co_await List(entry);
      std::set<std::string> object_names;
      for (const auto& object : files) {
        const auto name = object.Name();
        if (IsLowerHex(name, 62)) Fail("SHA-256 repositories are unsupported by Git history snapshots");
        if (!IsLowerHex(name, 38)) continue;
        if (object.Type() != FileType::File || !object_names.insert(name).second) {
          Fail("Invalid or duplicate loose Git object");
        }
        co_await Copy(object, target.Child(name), kMaxObjectBytes);
      }
    }
  }

 private:
  Task<void> CopyPacks(const FileReference& source, const File& destination) {
    auto entries = co_await List(source);
    struct Pack {
      const FileReference* data = nullptr;
      const FileReference* index = nullptr;
    };
    std::map<std::string, Pack> packs;
    for (const auto& entry : entries) {
      const auto name = entry.Name();
      const bool data = name.ends_with(".pack");
      if (!name.starts_with("pack-") || (!data && !name.ends_with(".idx"))) continue;
      auto hash = std::string_view(name);
      hash.remove_prefix(5);
      hash.remove_suffix(data ? 5 : 4);
      if (IsLowerHex(hash, 64)) Fail("SHA-256 repositories are unsupported by Git history snapshots");
      if (!IsLowerHex(hash, 40)) continue;
      auto& pack = packs[std::string(hash)];
      auto& found = data ? pack.data : pack.index;
      if (entry.Type() != FileType::File || found) Fail("Invalid or duplicate Git pack entry");
      found = &entry;
    }
    for (const auto& [hash, pack] : packs) {
      if (!pack.data || !pack.index) Fail("A Git pack or its index is missing. Retry after Git finishes updating the repository");
      const auto base = "pack-" + hash;
      co_await Copy(*pack.data, destination.Child(base + ".pack"), kMaxObjectBytes);
      co_await Copy(*pack.index, destination.Child(base + ".idx"), kMaxObjectBytes);
    }
  }

  std::shared_ptr<Stage> stage_;
  std::uint64_t bytes_written_ = 0;
  std::size_t entries_seen_ = 0;
};

Task<Entries> LocateMetadata(SnapshotWriter& writer, const FileReference& selected) {
  auto entries = co_await writer.List(selected);
  if (const auto* git = Find(entries, ".git")) {
    if (git->Type() != FileType::Directory) Fail("Choose a repository with a .git directory or select a bare repository");
    co_return co_await writer.List(*git);
  }
  co_return entries;
}

} // namespace

RepositorySource::RepositorySource(huxerui::File directory, std::shared_ptr<const void> owner, bool snapshot)
    : directory(std::move(directory)), owner_(std::move(owner)), snapshot_(snapshot) {}

huxerui::Task<RepositorySource> PrepareRepository(std::shared_ptr<const huxerui::FileReference> selected,
                                                  std::optional<huxerui::File> local_directory,
                                                  huxerui::File temporary_directory) {
  using huxerui::FileType;
  if (local_directory) {
    co_return RepositorySource(std::move(*local_directory), std::move(selected), false);
  }
  if (!selected || selected->Type() != FileType::Directory) Fail("The project is not an accessible directory");
  if (auto local = selected->AsFile()) {
    co_return RepositorySource(std::move(*local), std::move(selected), false);
  }

  auto stage = co_await huxerui::RunWorker(CreateStage, std::move(temporary_directory));
  auto directory = huxerui::File(fs::path(stage->path).generic_u8string());
  SnapshotWriter writer(stage);
  auto entries = co_await LocateMetadata(writer, *selected);
  if (Find(entries, "commondir")) Fail("Linked Git worktrees are unsupported by Git history snapshots");
  if (Find(entries, "reftable")) Fail("Git reftable storage is unsupported by Git history snapshots");

  const auto* head = Find(entries, "HEAD");
  const auto* objects = Find(entries, "objects");
  if (!head || head->Type() != FileType::File || !objects || objects->Type() != FileType::Directory) {
    Fail("Choose a Git working tree, its .git directory, or a bare repository");
  }
  const auto objects_path = directory.Child("objects");
  const auto refs_path = directory.Child("refs");
  co_await writer.MakeDirectory(objects_path);
  co_await writer.MakeDirectory(refs_path);
  co_await writer.WriteBareConfig(directory.Child("config"));

  co_await writer.CopyLooseRef(*head, directory.Child("HEAD"));
  for (const auto* name : {"packed-refs", "shallow"}) {
    if (const auto* file = Find(entries, name)) {
      if (file->Type() != FileType::File) Fail("Invalid Git metadata entry: " + std::string(name));
      co_await writer.Copy(*file, directory.Child(name), kMaxRefTableBytes);
    }
  }
  if (const auto* refs = Find(entries, "refs")) {
    if (refs->Type() != FileType::Directory) Fail("Invalid Git references folder");
    co_await writer.CopyRefs(*refs, refs_path, 0, 4);
  }
  co_await writer.CopyObjects(*objects, objects_path);
  co_return RepositorySource(std::move(directory), std::move(stage), true);
}

} // namespace git_history
