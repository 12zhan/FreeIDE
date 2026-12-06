#pragma once

#include <string>

#include "file_source.h"

namespace folio {

/// Copies one dropped local file or directory into a writable directory and returns its base name.
/// Picker-backed file copies retain the provider grant. Directory copies require a destination
/// with a locally accessible path and use normal filesystem permissions.
/// Existing entries and overlapping paths are rejected. Local paths and directory entries are
/// checked for symlinks and, on Windows, reparse points. An opaque provider enforces its own
/// create-without-overwrite contract. Local checks assume paths are stable during the operation.
/// Copying is not transactional. An error may leave new files or part of a directory at the
/// destination. The caller may need to refresh the tree even on failure.
huxerui::Task<huxerui::IoResult<std::string>> CopyDroppedPath(FileSource destination, huxerui::File source);

} // namespace folio
