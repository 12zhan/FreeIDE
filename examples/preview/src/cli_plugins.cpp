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

#include <freeide_contract_identity.h>
#include <huxerui/app.h>

#include "file_plugins.h"
#include "fpk_archive.h"
#include "plugin_registry.h"

// These platform factories are exported by the pinned HuxerUI Windows SDK.
// Reuse the GUI's native HTTPS transport and application-directory resolution.
namespace huxerui::detail {
AppDirectories CreateWin32AppDirectories();
std::shared_ptr<HttpTransport> CreateWin32HttpTransport();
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
  std::shared_ptr<detail::HttpTransport> CreateHttpTransport() override { return detail::CreateWin32HttpTransport(); }
  void OnRuntimeStopped() override { stopped_ = true; }

  std::mutex mutex_;
  std::condition_variable ready_;
  std::queue<std::function<void()>> pending_;
  bool stopped_ = false;
};

std::string LowerAscii(std::string value) {
  for (auto& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return value;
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

enum class Command { List, Search, Install, Update };

Task<void> RunCommand(Command command, std::string operand, std::ostream& out, bool chinese) {
  if (command == Command::Search) {
    const auto query = LowerAscii(std::move(operand));
    for (const auto& entry : co_await FetchPluginRegistry()) {
      if (LowerAscii(entry.id + " " + entry.author + " " + entry.description).find(query) != std::string::npos) {
        out << entry.id << '\t' << entry.version << '\t' << entry.description << '\n';
      }
    }
    co_return;
  }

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

  const bool local = command == Command::Install && LowerAscii(operand).ends_with(".fpk");
  std::optional<RegistryPlugin> expected;
  std::optional<std::string> installed_digest;
  if (!local) {
    const auto existing = std::ranges::find_if(installed, [&](const auto& entry) { return entry.package.id == operand; });
    if (command == Command::Install && existing != installed.end()) {
      throw std::runtime_error("Plugin already installed. Use plugin update <id> --yes.");
    }
    if (command == Command::Update && existing == installed.end()) throw std::runtime_error("Plugin is not installed");
    if (existing != installed.end() && existing->pending_upgrade) {
      out << (chinese ? "打开 FreeIDE 以应用待处理的插件更新。\n" : "Launch FreeIDE to apply the pending plugin update.\n");
      co_return;
    }
    const auto registry = co_await FetchPluginRegistry();
    const auto result = std::ranges::find(registry, operand, &RegistryPlugin::id);
    if (result == registry.end()) throw std::runtime_error("No compatible release for this plugin ID");
    if (existing != installed.end()) {
      if (!IsNewerPluginVersion(result->version, existing->package.version)) {
        out << (chinese ? "没有兼容的更新版本。\n" : "No newer compatible release.\n");
        co_return;
      }
      installed_digest = existing->package.digest;
    }
    expected = *result;
  }

  std::optional<fpk::Archive> archive;
  if (local) archive.emplace(ReadLocalArchive(std::filesystem::u8path(operand)));
  else archive.emplace(fpk::Archive::Read(co_await DownloadRegistryPlugin(*expected)));
  const auto root_path = directories.temporary_directory.Path();
  const auto staged = archive->Extract(std::filesystem::u8path(root_path));
  const File directory(staged.Path().u8string());
  const auto package = InspectFilePlugin(directory);
  if (expected && (package.id != expected->id || package.version != expected->version)) {
    throw std::runtime_error("Downloaded package identity does not match the registry");
  }
  if (local) {
    const auto existing = std::ranges::find_if(installed, [&](const auto& entry) { return entry.package.id == package.id; });
    if (existing != installed.end() && existing->package.digest != package.digest) {
      if (existing->pending_upgrade) throw std::runtime_error("Launch FreeIDE to apply the pending update first");
      if (existing->package.version == package.version) throw std::runtime_error("A different package uses the same plugin ID and version");
      installed_digest = existing->package.digest;
    }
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
  if (args.size() == 2 && args[1] == "list") {
    command = Command::List;
  } else if ((args.size() == 2 || args.size() == 3) && args[1] == "search") {
    command = Command::Search;
    if (args.size() == 3) operand = args[2];
  } else if (args.size() == 4 && (args[1] == "install" || args[1] == "update") && args[3] == "--yes" &&
             !args[2].empty() && !args[2].starts_with('-')) {
    command = args[1] == "install" ? Command::Install : Command::Update;
    operand = args[2];
    if ((command == Command::Update || !LowerAscii(operand).ends_with(".fpk")) &&
        !freeide::plugins::detail::IsIdentity(operand)) {
      err << (chinese ? "插件 ID 无效。\n" : "Invalid plugin ID.\n");
      return 2;
    }
  } else {
    err << "FreeIDE plugin list\nFreeIDE plugin search [query]\n"
           "FreeIDE plugin install <file.fpk|id> --yes\nFreeIDE plugin update <id> --yes\n";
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
