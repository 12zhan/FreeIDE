#pragma once

#include <memory>

#include <huxerui/file.h>

namespace git_history {

/// Keep a copy of this value alive while libgit2 uses directory.
class RepositorySource {
 public:
  huxerui::File directory;

  /// True when directory is an app-owned, bare snapshot of the selected Git metadata.
  [[nodiscard]] bool IsSnapshot() const noexcept { return snapshot_; }

 private:
  RepositorySource(huxerui::File directory, std::shared_ptr<const void> owner, bool snapshot);

  std::shared_ptr<const void> owner_;
  bool snapshot_;

  friend huxerui::Task<RepositorySource> PrepareRepository(huxerui::FileReference selected,
                                                           huxerui::File temporary_directory);
};

/// Retains a local picker grant or stages an ordinary SHA-1 Git repository under the app's temporary directory.
/// The provider snapshot is a bounded best-effort view of a live repository. Failures throw an exception.
huxerui::Task<RepositorySource> PrepareRepository(huxerui::FileReference selected, huxerui::File temporary_directory);

} // namespace git_history
