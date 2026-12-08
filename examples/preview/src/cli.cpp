#include "cli.h"

#include <huxerui/richeditor/format.h>

#include "cli_plugins.h"

#include "formula.h"

#include <huxerui/file.h>

#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace folio {
namespace {

constexpr std::string_view kAppName =
#ifdef FREEIDE_APP_NAME
    FREEIDE_APP_NAME;
#else
    "FreeIDE";
#endif

constexpr std::string_view kAppVersion = FREEIDE_APP_VERSION;
constexpr std::string_view kConvertUsage = "convert [--lossy] [--] <input> <output|->";

#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
constexpr std::string_view kPluginList = "plugin list";
constexpr std::string_view kPluginSearch = "plugin search [query]";
constexpr std::string_view kPluginInstall = "plugin install <file.fpk|id> --yes";
constexpr std::string_view kPluginUpdate = "plugin update <id> --yes";
#endif

enum class CliLocale { En, Zh };

std::string LowerAscii(std::string_view value) {
  std::string out(value);
  for (char& ch : out) {
    if ('A' <= ch && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

CliLocale DetectCliLocale() {
  for (const char* env_name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    if (const char* value = std::getenv(env_name); value && *value) {
      const auto lang = LowerAscii(value);
      return lang == "zh" || lang.starts_with("zh_") || lang.starts_with("zh-") || lang.starts_with("zh.")
          ? CliLocale::Zh : CliLocale::En;
    }
  }
#ifdef _WIN32
  if (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE) return CliLocale::Zh;
#endif
  return CliLocale::En;
}

std::string ProgramName(int argc, const char* const* argv) {
  if (argc > 0 && argv && argv[0] && *argv[0]) {
    std::string_view raw(argv[0]);
    const auto slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos && slash + 1 < raw.size()) {
      raw.remove_prefix(slash + 1);
    }
    return std::string(raw);
  }
  return std::string(kAppName);
}

void PrintHelp(std::ostream& out, std::string_view program, CliLocale locale) {
  const bool zh = locale == CliLocale::Zh;
  out << kAppName << ' ' << kAppVersion << (zh ? " - 源码与文本编辑器\n\n" : " - Source and text editor\n\n")
      << (zh ? "用法:\n" : "Usage:\n")
      << "  " << program << (zh ? "                           启动图形界面\n" : "                           Launch the GUI\n")
      << "  " << program << " [--lang <en|zh>] <command> [args]\n\n"
      << (zh ? "子命令:\n" : "Commands:\n")
      << "  help, -h, --help\n      " << (zh ? "显示帮助。\n" : "Show help.\n")
      << "  version, -V, --version\n      " << (zh ? "显示版本。\n" : "Show the application version.\n")
      << "  agent\n      " << (zh ? "显示面向 AI Agent 的使用指南。\n" : "Show usage guidance for AI agents.\n")
      << "  " << kConvertUsage << "\n      "
      << (zh ? "转换 RichEditor JSON (.json) 或 Markdown (.md, .markdown)。\n      "
             : "Convert RichEditor JSON (.json) or Markdown (.md, .markdown).\n      ")
      << (zh ? "输出为 - 时，将另一种格式写至标准输出。默认拒绝有损转换。\n"
             : "Use - for the opposite format on stdout. Conversion is strict by default.\n");
#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
  out << "  " << kPluginList << "\n      " << (zh ? "列出已安装的插件。\n" : "List installed plugins.\n")
      << "  " << kPluginSearch << "\n      " << (zh ? "搜索插件注册表。\n" : "Search the plugin registry.\n")
      << "  " << kPluginInstall << "\n      "
      << (zh ? "安装本地 .fpk 或注册表中的插件。\n" : "Install a local .fpk or a plugin from the registry.\n")
      << "  " << kPluginUpdate << "\n      "
      << (zh ? "从注册表更新指定的已安装插件。\n" : "Update the specified installed plugin from the registry.\n");
#endif
}

void PrintAgentGuide(std::ostream& out, std::string_view program, CliLocale locale) {
  const bool zh = locale == CliLocale::Zh;
  out << "# " << kAppName << (zh ? " Agent 指南\n\n" : " Agent Guide\n\n")
      << "- `" << program << " help` " << (zh ? "显示当前构建支持的指令。\n" : "shows commands supported by this build.\n")
      << "- `" << program << " version` " << (zh ? "显示应用版本。\n" : "prints the application version.\n")
      << "- `" << program << ' ' << kConvertUsage << "` "
      << (zh ? "无界面地转换 `.json`（RichEditor）与 `.md` 或 `.markdown`。\n"
             : "converts `.json` (RichEditor) and `.md` or `.markdown` without starting the GUI.\n")
      << (zh ? "  输出为 `-` 时，将另一种格式写至标准输出。诊断写至标准错误。默认拒绝有损转换。\n"
             : "  Use `-` for the opposite format on stdout. Diagnostics go to stderr. Conversion is strict by default.\n")
      << (zh ? "  转换可保留公式及行内图片引用。附件文件不会随之复制。\n"
             : "  Conversion supports formulas and inline image references. Attachment files are left in place.\n");
#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
  out << "- `" << program << ' ' << kPluginList << "`\n"
      << "- `" << program << ' ' << kPluginSearch << "`\n"
      << "- `" << program << ' ' << kPluginInstall << "`\n"
      << "- `" << program << ' ' << kPluginUpdate << "`\n"
      << (zh ? "  插件安装和更新须显式传入 `--yes`。请仅安装可信任的原生插件。\n"
             : "  Installation and updates require explicit `--yes`. Install native plugins only from sources you trust.\n");
#endif
  out << (zh ? "- 退出码 0 表示成功，1 表示操作失败，2 表示用法错误。\n"
             : "- Exit code 0 indicates success, 1 an operation failure, and 2 a usage error.\n");
}

const huxerui::richeditor::DocumentCodec* ConversionCodec(const std::filesystem::path& path) {
  const auto extension = path.extension().u8string();
  const auto lower = LowerAscii({reinterpret_cast<const char*>(extension.data()), extension.size()});
  if (lower == ".json") return &huxerui::richeditor::JsonCodec();
  if (lower == ".md" || lower == ".markdown") return &DocumentMarkdown();
  return nullptr;
}

// Stage beside the destination so replacement stays on the same filesystem.
std::optional<std::string> WriteConvertedFile(const std::filesystem::path& path, std::string_view text) {
  namespace fs = std::filesystem;
  using namespace huxerui;

  std::error_code error;
  const auto parent = fs::canonical(path.has_parent_path() ? path.parent_path() : fs::path("."), error);
  if (error) return error.message();
  const auto destination = parent / path.filename();
  const auto status = fs::symlink_status(destination, error);
  if (error && error != std::errc::no_such_file_or_directory) return error.message();
  if (fs::exists(status) && !fs::is_regular_file(status)) {
    return "destination must be a regular file";
  }

  const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
  for (int attempt = 0; attempt < 32; ++attempt) {
    const std::string name = ".freeide-convert-" + std::to_string(seed) + "-" + std::to_string(attempt) + ".tmp";
    const auto stage = parent / name;
    auto stream = File(stage.u8string()).OpenRandomAccess(FileAccessMode::WriteOnly, FileOpenMode::CreateNew);
    if (!stream.Succeeded()) {
      if (stream.Error().code == IoErrorCode::AlreadyExists) continue;
      return stream.Error().message;
    }
    struct CleanupStage {
      const fs::path& stage;
      ~CleanupStage() {
        if (committed) return;
        std::error_code ignored;
        fs::remove(stage, ignored);
      }
      bool committed = false;
    } cleanup{stage};
    // Destroy the stream before cleanup, even if a write fails with the file still open on Windows.
    auto file = std::move(stream).Value();
    const auto written = file.WriteAt(0, std::as_bytes(std::span(text)));
    if (!written.Succeeded()) return written.Error().message;
    const auto closed = file.Close();
    if (!closed.Succeeded()) return closed.Error().message;
#ifndef _WIN32
    if (fs::is_regular_file(status) && status.permissions() != fs::perms::unknown) {
      fs::permissions(stage, status.permissions(), error);
      if (error) return error.message();
    }
#endif
    fs::rename(stage, destination, error);
    if (error) return error.message();
    cleanup.committed = true;
    return std::nullopt;
  }
  return "could not allocate a temporary file";
}

int HandleConvert(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err,
                  std::string_view program, CliLocale locale) {
  using namespace huxerui::richeditor;
  const bool zh = locale == CliLocale::Zh;
  bool lossy = false;
  bool options = true;
  std::vector<std::string_view> positional;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const auto arg = args[i];
    if (options && arg == "--") {
      options = false;
    } else if (options && arg == "--lossy") {
      lossy = true;
    } else if (options && arg.starts_with('-') && arg != "-") {
      err << program << ": " << (zh ? "未知选项: " : "unknown option: ") << arg << '\n';
      return 2;
    } else {
      positional.push_back(arg);
    }
  }
  if (positional.size() != 2) {
    err << (zh ? "用法: " : "Usage: ") << program << ' ' << kConvertUsage << '\n';
    return 2;
  }

  const auto& input = positional[0];
  const auto& output = positional[1];
  const std::filesystem::path input_path(std::u8string(input.begin(), input.end()));
  const auto* input_codec = ConversionCodec(input_path);
  if (!input_codec) {
    err << program << ": " << (zh ? "仅支持 .json / .md / .markdown 输入: "
                                  : "input must be .json, .md, or .markdown: ") << input << '\n';
    return 2;
  }
  std::filesystem::path output_path;
  const DocumentCodec* output_codec;
  if (output == "-") {
    output_codec = input_codec == &JsonCodec() ? static_cast<const DocumentCodec*>(&DocumentMarkdown()) : &JsonCodec();
  } else {
    output_path = std::filesystem::path(std::u8string(output.begin(), output.end()));
    output_codec = ConversionCodec(output_path);
    if (!output_codec) {
      err << program << ": " << (zh ? "输出须为 .json / .md / .markdown 或 -: "
                                    : "output must be .json, .md, .markdown, or -: ") << output << '\n';
      return 2;
    }
  }

  std::error_code error;
  const auto canonical_input = std::filesystem::canonical(input_path, error);
  const auto read_error = [&](std::string_view detail) {
    err << program << ": " << (zh ? "无法读取文件: " : "cannot read file: ") << input << ": " << detail << '\n';
    return 1;
  };
  if (error) return read_error(error.message());
  const auto bytes = huxerui::File(canonical_input.u8string()).ReadBytes();
  if (!bytes.Succeeded()) return read_error(bytes.Error().message);
  std::string_view source;
  if (!bytes.Value().empty()) {
    source = {reinterpret_cast<const char*>(bytes.Value().data()), bytes.Value().size()};
  }
  if (source.starts_with("\xef\xbb\xbf")) source.remove_prefix(3);

  const LossPolicy policy = lossy ? LossPolicy::AllowLoss : LossPolicy::Strict;
  const auto imported = input_codec->Import(source, policy);
  for (const auto& issue : imported.issues) {
    err << "import [" << issue.code << "]: " << issue.message << '\n';
  }
  if (!imported.document) return 1;

  const auto exported = output_codec->Export(*imported.document, policy);
  for (const auto& issue : exported.issues) {
    err << "export [" << issue.code << "]: " << issue.message << '\n';
  }
  if (!exported.text) return 1;

  if (output == "-") {
    out << *exported.text << std::flush;
    if (out) return 0;
    err << program << ": " << (zh ? "无法写入标准输出。\n" : "cannot write stdout.\n");
    return 1;
  }
  if (const auto failure = WriteConvertedFile(output_path, *exported.text)) {
    err << program << ": " << (zh ? "无法写入文件: " : "cannot write file: ") << output << ": " << *failure << '\n';
    return 1;
  }
  return 0;
}

bool IsHelpCommand(std::string_view arg) {
  return arg == "help" || arg == "--help" || arg == "-h";
}

bool IsVersionCommand(std::string_view arg) {
  return arg == "version" || arg == "--version" || arg == "-V";
}

bool IsCliRequest(int argc, const char* const* argv) {
  if (argc <= 1 || !argv || !argv[1]) return false;
  const std::string_view first(argv[1]);
#ifdef _WIN32
  // The SDK consumes these from the original Windows command line on GUI startup.
  if (first == "--huxerui-notification-activate" || first == "--huxerui-notification-payload") return false;
#endif
  return first.starts_with('-') || IsHelpCommand(first) || IsVersionCommand(first) ||
      first == "agent" || first == "convert" || first == "plugin";
}

#ifdef _WIN32
bool HasOutputHandle(HANDLE handle) {
  return handle && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN;
}

class WindowsOutput final : public std::streambuf {
 public:
  WindowsOutput(DWORD id, HANDLE inherited)
      : handle_(HasOutputHandle(inherited) ? inherited : GetStdHandle(id)) {
    if (!HasOutputHandle(handle_)) {
      HANDLE console = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_EXISTING, 0, nullptr);
      if (console != INVALID_HANDLE_VALUE) {
        handle_ = console;
        close_handle_ = true;
      }
    }
    DWORD mode;
    console_ = GetConsoleMode(handle_, &mode) != 0;
  }

  ~WindowsOutput() override {
    if (close_handle_) CloseHandle(handle_);
  }

 protected:
  std::streamsize xsputn(const char* data, std::streamsize count) override {
    if (count == 0) return 0;
    if (console_) {
      if (count > (std::numeric_limits<int>::max)()) return 0;
      const int size = static_cast<int>(count);
      const int wide_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, size, nullptr, 0);
      if (wide_size == 0) return 0;
      std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
      if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, size, wide.data(), wide_size)) return 0;
      for (DWORD offset = 0; offset < static_cast<DWORD>(wide_size);) {
        constexpr DWORD max_chunk = 8192;
        DWORD chunk = static_cast<DWORD>(wide_size) - offset;
        if (chunk > max_chunk) {
          chunk = max_chunk;
          // Keep UTF-16 surrogate pairs together across console writes.
          if (wide[offset + chunk] >= 0xDC00 && wide[offset + chunk] <= 0xDFFF) --chunk;
        }
        DWORD written;
        if (!WriteConsoleW(handle_, wide.data() + offset, chunk, &written, nullptr) || written != chunk) return 0;
        offset += written;
      }
      return count;
    }
    std::streamsize offset = 0;
    while (offset < count) {
      constexpr DWORD max_chunk = 65536;
      const auto remaining = count - offset;
      const DWORD chunk = remaining > max_chunk ? max_chunk : static_cast<DWORD>(remaining);
      DWORD written;
      if (!WriteFile(handle_, data + offset, chunk, &written, nullptr) || written == 0) break;
      offset += written;
    }
    return offset;
  }

  int_type overflow(int_type value) override {
    if (traits_type::eq_int_type(value, traits_type::eof())) return traits_type::not_eof(value);
    const char ch = traits_type::to_char_type(value);
    return xsputn(&ch, 1) == 1 ? value : traits_type::eof();
  }

 private:
  HANDLE handle_;
  bool console_;
  bool close_handle_ = false;
};
#endif

} // namespace

std::optional<int> TryHandleCli(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  if (!IsCliRequest(argc, argv)) return std::nullopt;

  std::vector<std::string_view> positional;
  const std::string program = ProgramName(argc, argv);
  auto locale = DetectCliLocale();
  const auto language_usage = [&] {
    err << (locale == CliLocale::Zh ? "用法: " : "Usage: ") << program << " [--lang <en|zh>] <command> [args]\n";
    return 2;
  };
  bool options = true;
  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) continue;
    const std::string_view arg(argv[i]);
    if (options && (arg == "--lang" || arg.starts_with("--lang="))) {
      if (arg == "--lang" && (i + 1 == argc || !argv[i + 1])) return language_usage();
      const auto value = LowerAscii(arg == "--lang" ? std::string_view(argv[++i]) : arg.substr(7));
      if (value == "zh") locale = CliLocale::Zh;
      else if (value == "en") locale = CliLocale::En;
      else return language_usage();
      continue;
    }
    if (arg == "--") options = false;
    positional.push_back(arg);
  }

  if (positional.empty()) return language_usage();
  const auto command = positional[0];
  if (IsHelpCommand(command) || IsVersionCommand(command) || command == "agent") {
    if (positional.size() != 1) {
      err << (locale == CliLocale::Zh ? "用法: " : "Usage: ") << program << ' ' << command << '\n';
      return 2;
    }
    if (IsHelpCommand(command)) {
      PrintHelp(out, program, locale);
    } else if (command == "agent") {
      PrintAgentGuide(out, program, locale);
    } else {
      out << kAppName << ' ' << kAppVersion << '\n';
    }
    out.flush();
    if (out) return 0;
    err << program << ": " << (locale == CliLocale::Zh ? "无法写入标准输出。\n" : "cannot write stdout.\n");
    return 1;
  }
  if (command == "convert") {
    return HandleConvert(positional, out, err, program, locale);
  }
  if (command == "plugin") {
#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
    return HandleCliPlugin(positional, out, err, locale == CliLocale::Zh);
#else
    err << program << ": " << (locale == CliLocale::Zh ? "当前构建未启用插件管理。\n" : "plugin management is not enabled in this build.\n");
    return 1;
#endif
  }
  const bool option = command.starts_with('-');
  if (locale == CliLocale::Zh) {
    err << program << (option ? ": 未知选项 '" : ": 未知子命令 '") << command << "'\n"
        << "请运行 '" << program << " help' 查看用法。\n";
  } else {
    err << program << (option ? ": unknown option '" : ": unknown command '") << command << "'\n"
        << "Run '" << program << " help' for usage.\n";
  }
  return 2;
}

std::optional<int> RunCliIfRequested(int argc, const char* const* argv) {
  if (!IsCliRequest(argc, argv)) return std::nullopt;
#ifdef _WIN32
  const HANDLE stdout_handle = GetStdHandle(STD_OUTPUT_HANDLE);
  const HANDLE stderr_handle = GetStdHandle(STD_ERROR_HANDLE);
  if (!HasOutputHandle(stdout_handle) || !HasOutputHandle(stderr_handle)) {
    AttachConsole(ATTACH_PARENT_PROCESS);
  }
  // AttachConsole may replace standard handles. Keep each inherited pipe or file independently.
  WindowsOutput stdout_buffer(STD_OUTPUT_HANDLE, stdout_handle);
  WindowsOutput stderr_buffer(STD_ERROR_HANDLE, stderr_handle);
  std::ostream out(&stdout_buffer);
  std::ostream err(&stderr_buffer);
#else
  auto& out = std::cout;
  auto& err = std::cerr;
#endif
  try {
    return TryHandleCli(argc, argv, out, err);
  } catch (const std::exception& failure) {
    err << ProgramName(argc, argv) << ": " << failure.what() << '\n';
    return 1;
  }
}

} // namespace folio
