#include "source_save.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <span>

namespace folio {
namespace {
std::string StageName() {
  static std::atomic<unsigned> serial{0};
  return ".freeide-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) +
      "-" + std::to_string(serial.fetch_add(1, std::memory_order_relaxed));
}
} // namespace

using namespace huxerui;

IoResult<void> CommitSourceFile(const File& target, const std::string& expected, const std::string& text) {
  const auto parent = target.Parent();
  if (!parent) return IoResult<void>::Failure({IoErrorCode::Unsupported, "The file has no parent directory"});

  const auto staged = parent->Child(StageName() + ".tmp");
  auto output = staged.OpenRandomAccess(FileAccessMode::WriteOnly, FileOpenMode::CreateNew);
  if (!output.Succeeded()) return IoResult<void>::Failure(output.Error());
  const auto written = text.empty() ? IoResult<void>::Success() : output.Value().WriteAt(0, std::as_bytes(std::span(text)));
  const auto closed = output.Value().Close();
  if (!written.Succeeded() || !closed.Succeeded()) {
    (void)staged.Delete();
    return written.Succeeded() ? closed : written;
  }
  const auto current = target.ReadBytes();
  if (!current.Succeeded()) {
    (void)staged.Delete();
    return IoResult<void>::Failure(current.Error());
  }
  if (!std::ranges::equal(current.Value(), std::as_bytes(std::span(expected)))) {
    (void)staged.Delete();
    return IoResult<void>::Failure({IoErrorCode::AlreadyExists, "The original file changed outside " FREEIDE_APP_NAME});
  }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
  // Replacing a source file must preserve its executable and access bits.
  const auto path = [](const File& file) {
    const auto utf8 = file.Path();
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
  };
  std::error_code error;
  const auto permissions = std::filesystem::status(path(target), error).permissions();
  if (!error) std::filesystem::permissions(path(staged), permissions, error);
  if (error) {
    (void)staged.Delete();
    return IoResult<void>::Failure({IoErrorCode::Io, error.message()});
  }
#endif
  if (!staged.MoveTo(target, true)) {
    (void)staged.Delete();
    return IoResult<void>::Failure({IoErrorCode::Io, "Could not commit " + target.Name()});
  }
  return IoResult<void>::Success();
}

} // namespace folio
