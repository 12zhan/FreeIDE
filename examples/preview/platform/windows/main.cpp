#include <huxerui/app.h>

#include "cli.h"

#include <windows.h>
#include <shellapi.h>

#include <memory>
#include <string>
#include <vector>

int main() {
  int argc = 0;
  const std::unique_ptr<wchar_t*, decltype(&LocalFree)> wide(
      CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
  if (!wide) return 1;

  std::vector<std::string> utf8;
  utf8.reserve(argc);
  for (int i = 0; i < argc; ++i) {
    const auto* arg = wide.get()[i];
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arg, -1, nullptr, 0, nullptr, nullptr);
    if (size == 0) return 2;
    auto& text = utf8.emplace_back(static_cast<std::size_t>(size), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arg, -1, text.data(), size, nullptr, nullptr)) return 2;
    text.pop_back();
  }
  std::vector<const char*> argv;
  argv.reserve(utf8.size());
  for (const auto& arg : utf8) argv.push_back(arg.c_str());
  if (const auto code = folio::RunCliIfRequested(argc, argv.data())) {
    return *code;
  }
  return huxerui::RunApplication();
}
