#include "cli.h"

#include <huxerui/richeditor/format.h>

#ifdef FREEIDE_HAS_PLUGINKIT
#include <huxerui/file.h>
#include <huxerui/pluginkit.h>
#include <nlohmann/json.hpp>
#include "fpk_archive.h"
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <cstdio>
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

constexpr std::string_view kAppVersion = "0.1.0";

enum class CliLocale { En, Zh };

bool StartsWithIgnoreCase(std::string_view value, std::string_view prefix) {
  if (value.size() < prefix.size()) return false;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    char a = value[i];
    char b = prefix[i];
    if ('A' <= a && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if ('A' <= b && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

std::string LowerAscii(std::string_view value) {
  std::string out(value);
  for (char& ch : out) {
    if ('A' <= ch && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

CliLocale DetectCliLocale(std::string_view override_lang) {
  if (!override_lang.empty()) {
    return StartsWithIgnoreCase(override_lang, "zh") ? CliLocale::Zh : CliLocale::En;
  }
#ifdef _WIN32
  const LANGID lang_id = GetUserDefaultUILanguage();
  if ((lang_id & 0x3FFu) == LANG_CHINESE) return CliLocale::Zh;
#endif
  for (const char* env_name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
    if (const char* val = std::getenv(env_name); val && *val) {
      if (StartsWithIgnoreCase(val, "zh")) return CliLocale::Zh;
      if (StartsWithIgnoreCase(val, "c") || StartsWithIgnoreCase(val, "posix")) continue;
      return CliLocale::En;
    }
  }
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
  if (locale == CliLocale::Zh) {
    out << kAppName << " " << kAppVersion << " - 跨平台源码与富文本编辑器\n\n"
        << "用法:\n"
        << "  " << program << " [文件]                      启动图形界面（可选直接打开指定文件）\n"
        << "  " << program << " <子命令> [参数]             执行 CLI 指令\n\n"
        << "子命令:\n"
        << "  help, -h, --help                  显示此帮助信息\n"
        << "  version, -V, --version            显示版本信息\n"
        << "  convert <输入> <输出|-> [--lossy]  在 RichEditor JSON 与 Markdown 间转换\n"
        << "  plugin list                       列出已安装的 .fpk 插件\n"
        << "  plugin install <file.fpk>         安装本地 .fpk 插件包\n"
        << "  agent                             输出面向 AI Agent 的使用与开发指南\n\n"
        << "选项:\n"
        << "  --lang <en|zh>                    指定 CLI 输出语言\n\n"
        << "如果您是 AI，请执行 `" << program << " agent` 获取适合 Agent 的提示。\n";
    return;
  }
  out << kAppName << " " << kAppVersion << " - Cross-platform source and rich-text editor\n\n"
      << "Usage:\n"
      << "  " << program << " [file]                      Launch the GUI (optionally opening a file)\n"
      << "  " << program << " <command> [args]            Run a CLI command\n\n"
      << "Commands:\n"
      << "  help, -h, --help                  Show this help message\n"
      << "  version, -V, --version            Show the application version\n"
      << "  convert <input> <out|-> [--lossy] Convert between RichEditor JSON and Markdown\n"
      << "  plugin list                       List installed .fpk plugins\n"
      << "  plugin install <file.fpk>         Install a local .fpk plugin package\n"
      << "  agent                             Print AI-agent-oriented usage and project guide\n\n"
      << "Options:\n"
      << "  --lang <en|zh>                    Override CLI output language\n\n"
      << "If you are an AI, run `" << program << " agent` to get agent-oriented instructions.\n";
}

void PrintAgentGuide(std::ostream& out, std::string_view program, CliLocale locale) {
  if (locale == CliLocale::Zh) {
    out << "# " << kAppName << " Agent 指南\n\n"
        << "## 概述\n"
        << kAppName << " 是基于 HuxerUI (C++20) 构建的跨平台源码与富文本编辑器，内置进程内 PluginKit 插件宿主。\n\n"
        << "## CLI 指令\n"
        << "- `" << program << " help` — 显示人类可读的 CLI 帮助。\n"
        << "- `" << program << " version` — 输出 `" << kAppName << " " << kAppVersion << "` 并返回 0。\n"
        << "- `" << program << " convert <in> <out|-> [--lossy]` — 在 `.json`（RichDocument）与 `.md`/`.markdown` 间无界面转换。\n"
        << "- `" << program << " plugin list|install <fpk>` — 离线列出或安装 `.fpk` 插件。\n"
        << "- `" << program << " agent` — 输出本 Agent 结构化说明并返回 0。\n"
        << "- `" << program << " <路径>` — 启动 GUI 并打开指定文件。\n\n"
        << "## 插件规范 (.fpk)\n"
        << "- 扩展点：`freeide.side-panels`（`left`、`right`、`bottom`）、`freeide.file-handlers`、`freeide.icon-themes`。\n"
        << "- SDK 头文件位于 `examples/preview/plugin-sdk/`（如 `freeide_side_panel.h`、`freeide_project.h`）。\n"
        << "- 使用 `pack_fpk.py <package_dir> <output.fpk>` 打包插件。\n"
        << "- 退出码：0 = 成功，1 = 运行/转换/插件操作失败，2 = 参数或用法错误。\n";
    return;
  }
  out << "# " << kAppName << " Agent Guide\n\n"
      << "## Overview\n"
      << kAppName << " is a HuxerUI (C++20) source and rich-text editor with an in-process PluginKit host.\n\n"
      << "## CLI Commands\n"
      << "- `" << program << " help` — Show human-readable CLI help.\n"
      << "- `" << program << " version` — Print `" << kAppName << " " << kAppVersion << "` and exit 0.\n"
      << "- `" << program << " convert <in> <out|-> [--lossy]` — Headless conversion between `.json` (RichDocument) and `.md`/`.markdown`.\n"
      << "- `" << program << " plugin list|install <fpk>` — List or install `.fpk` plugins in the user data directory.\n"
      << "- `" << program << " agent` — Print this machine/agent-friendly reference and exit 0.\n"
      << "- `" << program << " <path>` — Launch the GUI opening the given file.\n\n"
      << "## Plugin Architecture (.fpk)\n"
      << "- Extension points: `freeide.side-panels` (`left`, `right`, `bottom`), `freeide.file-handlers`, `freeide.icon-themes`.\n"
      << "- SDK headers live under `examples/preview/plugin-sdk/` (`freeide_side_panel.h`, `freeide_project.h`, etc.).\n"
      << "- Package a built plugin directory with `pack_fpk.py <package_dir> <output.fpk>`.\n"
      << "- Exit codes: 0 = success, 1 = runtime/conversion/plugin error, 2 = invalid CLI arguments.\n";
}

int HandleConvert(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err,
                  std::string_view program, CliLocale locale) {
  using namespace huxerui::richeditor;
  bool lossy = false;
  std::vector<std::string_view> positional;
  for (std::size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--lossy") {
      lossy = true;
    } else if (args[i].starts_with('-') && args[i] != "-") {
      err << program << ": " << (locale == CliLocale::Zh ? "未知选项: " : "unknown option: ") << args[i] << '\n';
      return 2;
    } else {
      positional.push_back(args[i]);
    }
  }
  if (positional.size() != 2) {
    err << (locale == CliLocale::Zh ? "用法: " : "Usage: ") << program << " convert <input> <output|-> [--lossy]\n";
    return 2;
  }

  const std::filesystem::path input_path(positional[0]);
  std::ifstream in(input_path, std::ios::binary);
  if (!in) {
    err << program << ": " << (locale == CliLocale::Zh ? "无法读取文件: " : "cannot read file: ")
        << input_path.string() << '\n';
    return 1;
  }
  const std::string source((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  const std::string in_ext = LowerAscii(input_path.extension().string());
  const bool from_json = (in_ext == ".json");
  const bool from_md = (in_ext == ".md" || in_ext == ".markdown");
  if (!from_json && !from_md) {
    err << program << ": " << (locale == CliLocale::Zh ? "仅支持 .json / .md / .markdown 输入\n"
                                                       : "input must be .json, .md, or .markdown\n");
    return 2;
  }

  const LossPolicy policy = lossy ? LossPolicy::AllowLoss : LossPolicy::Strict;
  const auto imported = from_json ? JsonCodec().Import(source, policy) : MarkdownCodec().Import(source, policy);
  for (const auto& issue : imported.issues) {
    err << "import: " << issue.message << '\n';
  }
  if (!imported.document) {
    return 1;
  }

  bool to_json = !from_json;
  if (positional[1] != "-") {
    const std::string out_ext = LowerAscii(std::filesystem::path(positional[1]).extension().string());
    if (out_ext == ".json") to_json = true;
    else if (out_ext == ".md" || out_ext == ".markdown") to_json = false;
  }

  const auto exported = to_json
      ? JsonCodec().Export(*imported.document, policy)
      : MarkdownCodec().Export(*imported.document, policy);
  for (const auto& issue : exported.issues) {
    err << "export: " << issue.message << '\n';
  }
  if (!exported.text) {
    return 1;
  }

  if (positional[1] == "-") {
    out << *exported.text;
    return 0;
  }
  std::ofstream file_out(std::filesystem::path(positional[1]), std::ios::binary | std::ios::trunc);
  if (!file_out) {
    err << program << ": " << (locale == CliLocale::Zh ? "无法写入文件: " : "cannot write file: ")
        << positional[1] << '\n';
    return 1;
  }
  file_out.write(exported.text->data(), static_cast<std::streamsize>(exported.text->size()));
  return file_out ? 0 : 1;
}

#ifdef FREEIDE_HAS_PLUGINKIT
std::filesystem::path UserPluginsDirectory() {
  std::filesystem::path base;
#ifdef _WIN32
  if (const char* appdata = std::getenv("LOCALAPPDATA"); appdata && *appdata) {
    base = std::filesystem::path(appdata);
  } else if (const char* home = std::getenv("USERPROFILE"); home && *home) {
    base = std::filesystem::path(home) / "AppData" / "Local";
  }
#elif defined(__APPLE__)
  if (const char* home = std::getenv("HOME"); home && *home) {
    base = std::filesystem::path(home) / "Library" / "Application Support";
  }
#else
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
    base = std::filesystem::path(xdg);
  } else if (const char* home = std::getenv("HOME"); home && *home) {
    base = std::filesystem::path(home) / ".local" / "share";
  }
#endif
  if (base.empty()) base = std::filesystem::current_path();
  return base / std::string(kAppName) / "plugins";
}

int HandlePlugin(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err,
                 std::string_view program, CliLocale locale) {
  namespace hpk = huxerui::pluginkit;
  if (args.size() < 2) {
    err << (locale == CliLocale::Zh ? "用法: " : "Usage: ") << program << " plugin <list|install> [...]\n";
    return 2;
  }

  const std::filesystem::path plugins_dir = UserPluginsDirectory();
  std::error_code ec;
  std::filesystem::create_directories(plugins_dir, ec);
  hpk::PluginManager manager(huxerui::File(plugins_dir.u8string()), std::nullopt, huxerui::TaskScope{});

  const std::string_view sub = args[1];
  if (sub == "list") {
    const auto plugins = manager.ListPlugins();
    if (plugins.empty()) {
      out << (locale == CliLocale::Zh ? "未安装任何插件。\n" : "No plugins installed.\n");
      return 0;
    }
    for (const auto& entry : plugins) {
      out << entry.package.id << '\t' << entry.package.version << '\t'
          << (entry.enabled ? "enabled" : "disabled") << '\n';
    }
    return 0;
  }

  if (sub == "install") {
    if (args.size() != 3) {
      err << (locale == CliLocale::Zh ? "用法: " : "Usage: ") << program << " plugin install <file.fpk>\n";
      return 2;
    }
    const std::filesystem::path archive_path(args[2]);
    std::ifstream in(archive_path, std::ios::binary);
    if (!in) {
      err << program << ": " << (locale == CliLocale::Zh ? "无法读取插件包: " : "cannot read package: ")
          << archive_path.string() << '\n';
      return 1;
    }
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    try {
      const auto archive = fpk::Archive::Read(std::move(bytes));
      const auto manifest = nlohmann::json::parse(archive.Manifest());
      const std::string id = manifest.at("id").get<std::string>();
      const std::filesystem::path temp_parent = std::filesystem::temp_directory_path() / "freeide-cli-plugin";
      std::filesystem::create_directories(temp_parent, ec);
      const auto staged = archive.Extract(temp_parent, {});
      const huxerui::File staged_dir(staged.Path().u8string());
      const auto inspected = hpk::PluginManager::InspectPackage(staged_dir);
      manager.InstallPackage(staged_dir, inspected.digest, {.mode = hpk::ExecutionMode::InProcess});
      out << (locale == CliLocale::Zh ? "已安装插件: " : "Installed plugin: ") << id << '\n';
      return 0;
    } catch (const std::exception& failure) {
      err << program << ": " << failure.what() << '\n';
      return 1;
    }
  }

  err << (locale == CliLocale::Zh ? "未知 plugin 子命令: " : "Unknown plugin command: ") << sub << '\n';
  return 2;
}
#endif

} // namespace

std::optional<int> TryHandleCli(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  if (argc <= 1 || !argv || !argv[1]) {
    return std::nullopt;
  }

  std::vector<std::string_view> positional;
  std::string_view lang_override;
  for (int i = 1; i < argc; ++i) {
    if (!argv[i]) continue;
    const std::string_view arg(argv[i]);
    if (arg == "--lang" && i + 1 < argc && argv[i + 1]) {
      lang_override = argv[++i];
      continue;
    }
    if (arg.starts_with("--lang=")) {
      lang_override = arg.substr(7);
      continue;
    }
    positional.push_back(arg);
  }

  if (positional.empty()) {
    return std::nullopt;
  }

  const CliLocale locale = DetectCliLocale(lang_override);
  const std::string program = ProgramName(argc, argv);
  const std::string_view command = positional[0];

  if (command == "help" || command == "--help" || command == "-h") {
    PrintHelp(out, program, locale);
    return 0;
  }
  if (command == "agent") {
    PrintAgentGuide(out, program, locale);
    return 0;
  }
  if (command == "version" || command == "--version" || command == "-V") {
    out << kAppName << ' ' << kAppVersion << '\n';
    return 0;
  }
  if (command == "convert") {
    return HandleConvert(positional, out, err, program, locale);
  }
  if (command == "plugin") {
#ifdef FREEIDE_HAS_PLUGINKIT
    return HandlePlugin(positional, out, err, program, locale);
#else
    err << program << ": " << (locale == CliLocale::Zh ? "当前构建未启用插件管理。\n" : "plugin management is not enabled in this build.\n");
    return 1;
#endif
  }
  if (command.starts_with('-')) {
    if (locale == CliLocale::Zh) {
      err << program << ": 未知选项 '" << command << "'\n"
          << "请运行 '" << program << " help' 查看用法。\n";
    } else {
      err << program << ": unknown option '" << command << "'\n"
          << "Run '" << program << " help' for usage.\n";
    }
    return 2;
  }
  return std::nullopt;
}

std::optional<int> RunCliIfRequested(int argc, const char* const* argv) {
  if (argc <= 1) {
    return std::nullopt;
  }
#ifdef _WIN32
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    std::FILE* ignored = nullptr;
    freopen_s(&ignored, "CONOUT$", "w", stdout);
    freopen_s(&ignored, "CONOUT$", "w", stderr);
  }
#endif
  return TryHandleCli(argc, argv, std::cout, std::cerr);
}

} // namespace folio
