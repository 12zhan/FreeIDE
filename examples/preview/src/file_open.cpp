#include "file_open.h"

#include <algorithm>
#include <array>
#include <string_view>

#if defined(_WIN32)
#include <filesystem>
#include <huxerui/windows/platform_registry.h>
#include <ShlObj_core.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#include <gio/gio.h>
#endif

namespace folio {
namespace {
using namespace huxerui;

bool HasBinaryBytes(std::string_view bytes) {
  return std::ranges::any_of(bytes, [](unsigned char byte) {
    return (byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r' && byte != '\f') || byte == 0x7f;
  });
}

bool HasBinaryExtension(std::string_view name) {
  const auto dot = name.rfind('.');
  if (dot == name.npos) return false;
  std::string extension(name.substr(dot));
  for (auto& c : extension) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
  }
  constexpr std::array binary_extensions{
      ".pdf", ".png", ".jpg", ".jpeg", ".gif", ".webp", ".ico", ".bmp", ".tiff", ".avif",
      ".mp3", ".wav", ".flac", ".ogg", ".mp4", ".mkv", ".mov", ".webm",
      ".zip", ".gz", ".7z", ".rar", ".tar", ".apk", ".doc", ".docx", ".xls", ".xlsx",
      ".ppt", ".pptx", ".odt", ".ods", ".exe", ".dll", ".msi", ".com", ".so", ".bin",
  };
  return std::ranges::find(binary_extensions, extension) != binary_extensions.end();
}

} // namespace

huxerui::Task<huxerui::IoResult<std::optional<DocumentSource>>> ResolveFileOpen(FileSource source) {
  using Result = huxerui::IoResult<std::optional<DocumentSource>>;
  if (source.Type() != FileType::File) {
    co_return Result::Failure({IoErrorCode::Unsupported, "Expected a file"});
  }
  const auto name = source.Name();
  if (HasBinaryExtension(name)) co_return Result::Success(std::nullopt);

  const auto local = source.AsFile();
  auto opened = source.Reference() ? co_await source.Reference()->OpenReadAsync()
                                   : co_await local->OpenReadAsync();
  if (!opened.Succeeded()) co_return Result::Failure(opened.Error());
  DocumentSource document{DocumentFormat::Source, {}};
  while (true) {
    auto chunk = co_await opened.Value().ReadAsync(64 * 1024);
    if (!chunk.Succeeded()) co_return Result::Failure(chunk.Error());
    const auto& bytes = chunk.Value();
    if (bytes.empty()) break;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (HasBinaryBytes(text)) co_return Result::Success(std::nullopt);
    document.bytes.insert(document.bytes.end(), bytes.begin(), bytes.end());
  }
  const auto text = document.Text();
  if (text.starts_with("%PDF-")) co_return Result::Success(std::nullopt);
  try {
    (void)AttributedText(std::string(text));
  } catch (const std::invalid_argument&) {
    co_return Result::Success(std::nullopt);
  }
  co_return Result::Success(std::move(document));
}

#if !defined(__APPLE__)
bool OpenWithSystem(const huxerui::WindowHandle& window, const huxerui::File& file) {
#if defined(_WIN32)
  const auto utf8 = file.Path();
  const std::filesystem::path path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
  const OPENASINFO info{path.c_str(), nullptr, OAIF_EXEC};
  const auto result = SHOpenWithDialog(huxerui::windows::GetPlatformWindow(window), &info);
  return SUCCEEDED(result) || result == HRESULT_FROM_WIN32(ERROR_CANCELLED) || result == E_ABORT;
#elif defined(__linux__) && !defined(__ANDROID__)
  (void)window;
  return g_app_info_launch_default_for_uri(file.ToUri().ToString().c_str(), nullptr, nullptr);
#else
  (void)window;
  (void)file;
  return false;
#endif
}
#endif

} // namespace folio
