#include "drop_copy.h"

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

#include <huxerui/task.h>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace folio {
namespace {

namespace fs = std::filesystem;
using huxerui::File;
using huxerui::FileType;
using huxerui::IoError;
using huxerui::IoErrorCode;
using huxerui::IoResult;
using huxerui::RunWorker;

const IoError kNameCollision{IoErrorCode::AlreadyExists, "A file or folder already uses that name"};
const IoError kOverlap{IoErrorCode::Unsupported, "The dropped folder overlaps the destination"};
const IoError kLink{IoErrorCode::Unsupported, "Symbolic links and reparse points cannot be copied or traversed"};

IoError PathError(const char* message, const std::error_code& error) {
  auto code = IoErrorCode::Io;
  if (error == std::errc::no_such_file_or_directory) {
    code = IoErrorCode::NotFound;
  } else if (error == std::errc::permission_denied || error == std::errc::read_only_file_system) {
    code = IoErrorCode::PermissionDenied;
  } else if (error == std::errc::file_exists) {
    code = IoErrorCode::AlreadyExists;
  }
  return {code, std::string(message) + ": " + error.message()};
}

std::string NameText(const fs::path& path) {
  const auto name = path.u8string();
  return std::string(name.begin(), name.end());
}

bool IsPathComponent(const fs::path& part) {
  if (part.empty() || part == "." || part == "..") {
    return false;
  }
#if defined(_WIN32)
  // Win32 can interpret a colon as a stream name and trim trailing dots and spaces.
  const auto& text = part.native();
  if (text.find_first_of(L":*?\"<>|") != text.npos || text.ends_with(L'.') || text.ends_with(L' ')) {
    return false;
  }
#endif
  return true;
}

IoResult<fs::path> LocalPath(const File& file) {
  const auto text = file.Path();
  if (text.empty() || text.find('\0') != text.npos) {
    return IoResult<fs::path>::Failure({IoErrorCode::Unsupported, "Expected a local filesystem path"});
  }
  fs::path path(std::u8string(text.begin(), text.end()));
  if (!path.is_absolute()) {
    return IoResult<fs::path>::Failure({IoErrorCode::Unsupported, "Expected an absolute local filesystem path"});
  }
#if defined(_WIN32)
  // Device namespaces can give special meanings to components and bypass Win32 path rules.
  auto windows_path = path;
  windows_path.make_preferred();
  if (windows_path.native().starts_with(L"\\\\.\\") || windows_path.native().starts_with(L"\\\\?\\")) {
    return IoResult<fs::path>::Failure({IoErrorCode::Unsupported, "Windows device paths cannot be copied"});
  }
#endif
  // A trailing separator can make an lstat-style check follow a directory symlink.
  if (path.has_relative_path() && path.filename().empty()) {
    path = path.parent_path();
  }
  for (const auto& part : path.relative_path()) {
    if (!IsPathComponent(part)) {
      return IoResult<fs::path>::Failure({IoErrorCode::Unsupported, "The drop uses an unsupported path component"});
    }
  }
  return IoResult<fs::path>::Success(std::move(path));
}

// A missing leaf is distinct from a failed inspection. Check Windows attributes explicitly
// because symlink_status alone does not reject every kind of reparse point (e.g. junctions).
IoResult<fs::file_type> EntryType(const fs::path& path) {
#if defined(_WIN32)
  const auto attributes = GetFileAttributesW(path.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    const auto error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
      return IoResult<fs::file_type>::Success(fs::file_type::not_found);
    }
    return IoResult<fs::file_type>::Failure(
        PathError("Could not inspect the drop path", {static_cast<int>(error), std::system_category()}));
  }
  if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    return IoResult<fs::file_type>::Failure(kLink);
  }
#endif
  std::error_code error;
  const auto status = fs::symlink_status(path, error);
  if (error == std::errc::no_such_file_or_directory) {
    return IoResult<fs::file_type>::Success(fs::file_type::not_found);
  }
  if (error) {
    return IoResult<fs::file_type>::Failure(PathError("Could not inspect the drop path", error));
  }
  if (fs::is_symlink(status)) {
    return IoResult<fs::file_type>::Failure(kLink);
  }
  return IoResult<fs::file_type>::Success(status.type());
}

IoResult<fs::file_type> PathType(const fs::path& path) {
  auto current = path.root_path();
  for (const auto& part : path.parent_path().relative_path()) {
    current /= part;
    const auto type = EntryType(current);
    if (!type.Succeeded()) {
      return type;
    }
    if (type.Value() != fs::file_type::directory) {
      return IoResult<fs::file_type>::Failure({IoErrorCode::NotFound, "A parent directory is unavailable"});
    }
  }
  return EntryType(path);
}

IoResult<void> RequireAbsent(const fs::path& path) {
  const auto type = EntryType(path);
  if (!type.Succeeded()) {
    return IoResult<void>::Failure(type.Error());
  }
  if (type.Value() != fs::file_type::not_found) {
    return IoResult<void>::Failure(kNameCollision);
  }
  return IoResult<void>::Success();
}

IoResult<void> CopyLocalEntry(const fs::path& source, const fs::path& target, fs::file_type type) {
  const auto absent = RequireAbsent(target);
  if (!absent.Succeeded()) {
    return absent;
  }
  std::error_code error;
  const bool created = type == fs::file_type::directory
      ? fs::create_directory(target, error)
      : fs::copy_file(source, target, fs::copy_options::none, error);
  if (error) {
    return IoResult<void>::Failure(PathError("Could not copy the drop entry", error));
  }
  return created ? IoResult<void>::Success() : IoResult<void>::Failure(kNameCollision);
}

template <typename Visit>
IoResult<void> VisitTree(const fs::path& root, Visit visit) {
  std::error_code error;
  fs::recursive_directory_iterator entry(root, error);
  const fs::recursive_directory_iterator end;
  while (!error && entry != end) {
    if (!IsPathComponent(entry->path().filename())) {
      return IoResult<void>::Failure({IoErrorCode::Unsupported, "The dropped folder contains an unsupported name"});
    }
    const auto type = EntryType(entry->path());
    if (!type.Succeeded()) {
      return IoResult<void>::Failure(type.Error());
    }
    if (type.Value() != fs::file_type::directory && type.Value() != fs::file_type::regular) {
      return IoResult<void>::Failure({IoErrorCode::Unsupported, "The dropped folder contains an unsupported entry"});
    }
    auto result = visit(entry->path(), type.Value());
    if (!result.Succeeded()) {
      return result;
    }
    entry.increment(error);
  }
  return error ? IoResult<void>::Failure(PathError("Could not list the dropped folder", error)) : IoResult<void>::Success();
}

IoResult<void> CopyLocalTree(const fs::path& source, const fs::path& destination, const fs::path& target) {
  // Filesystem identity catches case aliases and alternate roots that a text prefix misses.
  for (auto parent = destination;; parent = parent.parent_path()) {
    std::error_code error;
    if (fs::equivalent(source, parent, error)) {
      return IoResult<void>::Failure(kOverlap);
    }
    if (error) {
      return IoResult<void>::Failure(PathError("Could not compare the drop paths", error));
    }
    if (parent == parent.root_path()) {
      break;
    }
  }

  const auto absent = RequireAbsent(target);
  if (!absent.Succeeded()) {
    return absent;
  }

  // Validate the source tree before writing. Compare each directory to catch a destination
  // reached through a mount alias of a source descendant as well.
  const auto checked = VisitTree(source, [&](const fs::path& entry, fs::file_type type) {
    if (type == fs::file_type::directory) {
      std::error_code error;
      if (fs::equivalent(entry, destination, error)) {
        return IoResult<void>::Failure(kOverlap);
      }
      if (error) {
        return IoResult<void>::Failure(PathError("Could not compare the drop paths", error));
      }
    }
    return IoResult<void>::Success();
  });
  if (!checked.Succeeded()) {
    return checked;
  }
  const auto created = CopyLocalEntry(source, target, fs::file_type::directory);
  if (!created.Succeeded()) {
    return created;
  }
  return VisitTree(source, [&](const fs::path& entry, fs::file_type type) {
    return CopyLocalEntry(entry, target / entry.lexically_relative(source), type);
  });
}

struct PreparedDrop {
  std::string name;
  bool use_provider;
};

IoResult<PreparedDrop> PrepareDrop(File source, std::optional<File> local_destination, bool has_provider) {
  using Result = IoResult<PreparedDrop>;
  try {
    const auto from = LocalPath(source);
    if (!from.Succeeded()) {
      return Result::Failure(from.Error());
    }
    const auto name = from.Value().filename();
    if (name.empty()) {
      return Result::Failure({IoErrorCode::Unsupported, "The dropped path has no base name"});
    }
    const auto type = PathType(from.Value());
    if (!type.Succeeded()) {
      return Result::Failure(type.Error());
    }
    if (type.Value() == fs::file_type::not_found) {
      return Result::Failure({IoErrorCode::NotFound, "The dropped path no longer exists"});
    }
    const bool folder = type.Value() == fs::file_type::directory;
    if (!folder && type.Value() != fs::file_type::regular) {
      return Result::Failure({IoErrorCode::Unsupported, "Only ordinary files and folders can be copied"});
    }

    auto base_name = NameText(name);
    const bool use_provider = has_provider && !folder;
    if (use_provider && base_name.find_first_of("/\\:") != std::string::npos) {
      return Result::Failure({IoErrorCode::Unsupported, "The provider cannot safely use the dropped file name"});
    }
    if (local_destination) {
      const auto to = LocalPath(*local_destination);
      if (!to.Succeeded()) {
        return Result::Failure(to.Error());
      }
      const auto destination_type = PathType(to.Value());
      if (!destination_type.Succeeded()) {
        return Result::Failure(destination_type.Error());
      }
      if (destination_type.Value() != fs::file_type::directory) {
        return Result::Failure({IoErrorCode::NotFound, "The destination folder is unavailable"});
      }
      const auto target = to.Value() / name;
      if (use_provider) {
        const auto absent = RequireAbsent(target);
        if (!absent.Succeeded()) {
          return Result::Failure(absent.Error());
        }
      } else {
        const auto copied = folder ? CopyLocalTree(from.Value(), to.Value(), target)
                                   : CopyLocalEntry(from.Value(), target, type.Value());
        if (!copied.Succeeded()) {
          return Result::Failure(copied.Error());
        }
      }
    } else if (!use_provider) {
      return Result::Failure({IoErrorCode::Unsupported, "Folder drops require a local destination"});
    }
    return Result::Success({std::move(base_name), use_provider});
  } catch (const fs::filesystem_error& error) {
    return Result::Failure(PathError("Could not copy the drop path", error.code()));
  }
}

} // namespace

huxerui::Task<huxerui::IoResult<std::string>> CopyDroppedPath(FileSource destination, huxerui::File source) {
  using Result = huxerui::IoResult<std::string>;
  if (destination.Type() != FileType::Directory) {
    co_return Result::Failure({IoErrorCode::Unsupported, "Choose a destination folder"});
  }
  if (!destination.CanWrite()) {
    co_return Result::Failure({IoErrorCode::PermissionDenied, "The destination folder is read-only"});
  }
  const auto local_destination = destination.AsFile();
  auto prepared = co_await RunWorker(PrepareDrop, source, local_destination, destination.Reference() != nullptr);
  if (!prepared.Succeeded()) {
    co_return Result::Failure(prepared.Error());
  }
  auto drop = std::move(prepared.Value());
  if (drop.use_provider) {
    auto copied = co_await destination.CopyFileFromAsync(std::move(source), drop.name);
    if (!copied.Succeeded()) {
      co_return Result::Failure(copied.Error());
    }
    co_return Result::Success(copied.Value().Name());
  }
  co_return Result::Success(std::move(drop.name));
}

} // namespace folio
