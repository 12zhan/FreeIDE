#include "cli_plugins.h"

#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)

#include <algorithm>
#include <array>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <ostream>
#include <queue>
#include <stdexcept>

#include <huxerui/app.h>
#include <huxerui/pluginkit/plugin.h>

#include "file_plugins.h"
#include "fpk_archive.h"

// The pinned HuxerUI Windows SDK exports the GUI's directory resolver.
namespace huxerui::detail {
AppDirectories CreateWin32AppDirectories();
}

namespace folio {
namespace {
using namespace huxerui;
namespace hpk = huxerui::pluginkit;

class CliRuntime final : public Runtime {
 public:
  CliRuntime() : Runtime([this](std::function<void()> work) {
    std::lock_guard lock(mutex_);
    pending_.push(std::move(work));
    ready_.notify_one();
  }) {}

  ~CliRuntime() override { Retire(); }

  void Run(const Application& app, Task<void> task) {
    InitializeApplication(app, std::nullopt);
    UseApplicationTaskScope().Launch(std::move(task));
    while (!stopped_) {
      std::function<void()> work;
      {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return !pending_.empty(); });
        work = std::move(pending_.front());
        pending_.pop();
      }
      work();
    }
  }

 private:
  std::optional<AppDirectories> CreateAppDirectories() override { return detail::CreateWin32AppDirectories(); }
  void OnRuntimeStopped() override { stopped_ = true; }

  std::mutex mutex_;
  std::condition_variable ready_;
  std::queue<std::function<void()>> pending_;
  bool stopped_ = false;
};

bool IsFpkPath(std::string_view value) {
  constexpr std::string_view extension = ".fpk";
  if (value.size() < extension.size() || value.starts_with('-') || value.find("://") != std::string_view::npos) {
    return false;
  }
  return std::ranges::equal(value.substr(value.size() - extension.size()), extension, [](char actual, char expected) {
    return actual == expected || ('A' <= actual && actual <= 'Z' && actual - 'A' + 'a' == expected);
  });
}

fpk::Archive ReadLocalArchive(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("Cannot open the .fpk file");
  std::array<char, 64 * 1024> buffer;
  std::vector<std::uint8_t> bytes;
  while (input.read(buffer.data(), buffer.size()) || input.gcount() > 0) {
    const auto length = static_cast<std::size_t>(input.gcount());
    if (length > fpk::kMaxArchiveBytes - bytes.size()) throw std::runtime_error(".fpk exceeds 128 MiB");
    const auto* first = reinterpret_cast<const std::uint8_t*>(buffer.data());
    bytes.insert(bytes.end(), first, first + length);
  }
  if (input.bad() || !input.eof()) throw std::runtime_error("Cannot read the .fpk file");
  return fpk::Archive::Read(std::move(bytes));
}

enum class Command { List, Install, Update };

Task<void> RunCommand(Command command, std::string operand, std::ostream& out, bool chinese) {
  const auto directories = UseApplication().Directories();
  auto manager = std::make_shared<hpk::PluginManager>(directories.data_directory.Child("plugins"), std::nullopt,
                                                       UseApplicationTaskScope());
  RegisterFilePluginContracts(*manager);
  const auto installed = manager->ListPlugins();
  if (command == Command::List) {
    for (const auto& entry : installed) {
      out << entry.package.id << '\t' << entry.package.version << '\t' << (entry.enabled ? "enabled" : "disabled");
      if (entry.pending_upgrade) out << "\tpending:" << entry.pending_upgrade->version;
      out << '\n';
    }
    co_return;
  }

  const auto archive = ReadLocalArchive(std::filesystem::path(std::u8string(operand.begin(), operand.end())));
  const auto root_path = directories.temporary_directory.Path();
  const auto staged = archive.ExtractForHost(std::filesystem::path(std::u8string(root_path.begin(), root_path.end())),
                                             FREEIDE_PLUGIN_TARGET, hpk::detail::CppAbi);
  const File directory(staged.Path().u8string());
  const auto package = InspectFilePlugin(directory);
  const auto existing = std::ranges::find_if(installed, [&](const auto& entry) { return entry.package.id == package.id; });
  std::optional<std::string> installed_digest;
  if (command == Command::Update) {
    if (existing == installed.end()) throw std::runtime_error("Plugin is not installed: " + package.id);
    if (existing->pending_upgrade) throw std::runtime_error("Launch FreeIDE to apply the pending update first");
    installed_digest = existing->package.digest;
  } else if (existing != installed.end() && existing->package.digest != package.digest) {
    throw std::runtime_error("Plugin already installed. Use " + std::string(kPluginUpdate) + ".");
  }
  const auto result = co_await CommitFilePlugin(std::move(manager), directory, package.digest, std::move(installed_digest));
  out << package.id << '\t' << package.version << '\n';
  if (result == hpk::UpgradeStatus::RestartRequired) {
    out << (chinese ? "打开 FreeIDE 以应用插件更新。\n" : "Launch FreeIDE to apply the plugin update.\n");
  }
}

Task<void> RunPluginTask(CliRuntime& runtime, Command command, std::string operand, std::ostream& out,
                         std::ostream& err, bool chinese, int& exit_code) {
  try {
    co_await RunCommand(command, std::move(operand), out, chinese);
    out.flush();
    exit_code = out ? 0 : 1;
  } catch (const std::exception& error) {
    err << "FreeIDE plugin: " << error.what() << '\n';
  }
  runtime.RequestShutdown();
}
} // namespace

int HandleCliPlugin(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err, bool chinese) {
  Command command;
  std::string operand;
  if (args.size() == 2 && args[1] == "browse") {
    out << "https://github.com/Free-IDE\n" << std::flush;
    return out ? 0 : 1;
  }
  if (args.size() == 2 && args[1] == "list") {
    command = Command::List;
  } else if (args.size() == 4 && (args[1] == "install" || args[1] == "update") && args[3] == "--yes" &&
             IsFpkPath(args[2])) {
    command = args[1] == "install" ? Command::Install : Command::Update;
    operand = args[2];
  } else {
    err << "FreeIDE " << kPluginList << '\n' << "FreeIDE " << kPluginBrowse << '\n'
        << "FreeIDE " << kPluginInstall << '\n' << "FreeIDE " << kPluginUpdate << '\n';
    return 2;
  }

  int exit_code = 1;
  try {
    const Application application([]() -> View { return {}; });
    CliRuntime runtime;
    runtime.Run(application, RunPluginTask(runtime, command, std::move(operand), out, err, chinese, exit_code));
  } catch (const std::exception& error) {
    err << "FreeIDE plugin: " << error.what() << '\n';
  }
  return exit_code;
}

} // namespace folio
#endif
