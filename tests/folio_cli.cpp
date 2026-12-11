#include "../src/cli.h"

#include <initializer_list>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void Require(bool passed, const char* failure) {
  if (!passed) throw std::runtime_error(failure);
}

struct Result {
  std::optional<int> code;
  std::string out;
  std::string err;
};

Result Cli(std::initializer_list<const char*> args) {
  std::vector<const char*> argv{"/test/FreeIDE"};
  argv.insert(argv.end(), args);
  std::ostringstream out;
  std::ostringstream err;
  const auto code = folio::TryHandleCli(static_cast<int>(argv.size()), argv.data(), out, err);
  return {code, out.str(), err.str()};
}

void GeneralCommands() {
  Require(!Cli({}).code, "no arguments must launch the GUI");
  Require(!Cli({"普通文档.md"}).code, "a Markdown file argument must launch the GUI");
  Require(!Cli({"settings.json"}).code, "a JSON file argument must launch the GUI");
#ifdef _WIN32
  Require(!Cli({"--huxerui-notification-activate"}).code, "Windows activation must reach the GUI");
#endif
  const auto help = Cli({"--lang", "zh", "-h"});
  Require(help.code == 0 && help.out.find("用法") != std::string::npos && help.err.empty(), "Chinese help missing");
  const auto guide = Cli({"agent", "--lang=en"});
  Require(guide.code == 0 && guide.out.find("Agent Guide") != std::string::npos &&
              guide.out.find("FreeIDE help") != std::string::npos && guide.err.empty(), "agent guide missing");
  Require(help.out.find("plugin list") == std::string::npos && guide.out.find("plugin install") == std::string::npos,
          "build without PluginKit advertises plugin commands");
  Require(help.out.find(".fpk") == std::string::npos && guide.out.find(".fpk") == std::string::npos,
          "help must not advertise legacy plugin archives");
  const auto plugin = Cli({"--lang=en", "plugin", "install", "example.hpk", "--yes"});
  Require(plugin.code == 1 && plugin.out.empty() &&
              plugin.err.find("plugin management is not enabled") != std::string::npos,
          "build without PluginKit must reject plugin operations");
  Require(Cli({"--version"}).out == std::string("FreeIDE ") + FREEIDE_APP_VERSION + "\n", "wrong version output");
  Require(Cli({"--lang"}).code == 2, "missing language value must fail");
  Require(Cli({"--lang=xx", "help"}).code == 2, "unknown language must fail");
  Require(Cli({"--lang=en"}).code == 2, "language without command must fail");
  Require(Cli({"help", "unexpected"}).code == 2, "extra help argument must fail");
  Require(Cli({"--unexpected"}).code == 2, "unknown option must fail");
}

void OutputFailure() {
  const char* argv[]{"FreeIDE", "help", "--lang=en"};
  std::ostream failed_stream(nullptr);
  std::ostringstream err;
  Require(folio::TryHandleCli(3, argv, failed_stream, err) == 1 && err.str().find("cannot write stdout") != std::string::npos,
          "stdout write failure must have nonzero status and a diagnostic");
}

} // namespace

int main() {
  try {
    GeneralCommands();
    OutputFailure();
  } catch (const std::exception& failure) {
    std::cerr << failure.what() << '\n';
    return 1;
  }
}
