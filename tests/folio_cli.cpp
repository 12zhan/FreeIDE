#include "../examples/preview/src/cli.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

void Require(bool passed, const char* failure) {
  if (!passed) throw std::runtime_error(failure);
}

struct TemporaryDirectory {
  TemporaryDirectory() : original(fs::current_path()) {
    const auto parent = fs::temp_directory_path();
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int i = 0; i < 32; ++i) {
      auto candidate = parent / ("freeide-cli-test-" + std::to_string(seed) + "-" + std::to_string(i));
      if (fs::create_directory(candidate)) {
        path = std::move(candidate);
        fs::current_path(path);
        return;
      }
    }
    throw std::runtime_error("could not create test directory");
  }

  ~TemporaryDirectory() {
    std::error_code error;
    fs::current_path(original, error);
    fs::remove_all(path, error);
  }

  fs::path original;
  fs::path path;
};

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

void Write(const fs::path& path, std::string_view value) {
  std::ofstream out(path, std::ios::binary);
  out << value;
  out.close();
  Require(static_cast<bool>(out), "test setup could not write file");
}

std::string Read(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  Require(static_cast<bool>(in), "test could not read output");
  std::ostringstream contents;
  contents << in.rdbuf();
  return contents.str();
}

void GeneralCommands() {
  Require(!Cli({}).code, "no arguments must launch the GUI");
  Require(!Cli({"普通文档.md"}).code, "a file argument must launch the GUI");
#ifdef _WIN32
  Require(!Cli({"--huxerui-notification-activate"}).code, "Windows activation must reach the GUI");
#endif
  const auto help = Cli({"--lang", "zh", "-h"});
  Require(help.code == 0 && help.out.find("用法") != std::string::npos && help.err.empty(), "Chinese help missing");
  const auto guide = Cli({"agent", "--lang=en"});
  Require(guide.code == 0 && guide.out.find("Attachment files") != std::string::npos && guide.err.empty(),
          "agent guide missing");
  Require(help.out.find("plugin list") == std::string::npos && guide.out.find("plugin install") == std::string::npos,
          "build without PluginKit advertises plugin commands");
  Require(Cli({"--version"}).out == std::string("FreeIDE ") + FREEIDE_APP_VERSION + "\n", "wrong version output");
  Require(Cli({"--lang"}).code == 2, "missing language value must fail");
  Require(Cli({"--lang=xx", "help"}).code == 2, "unknown language must fail");
  Require(Cli({"--lang=en"}).code == 2, "language without command must fail");
  Require(Cli({"help", "unexpected"}).code == 2, "extra help argument must fail");
  Require(Cli({"--unexpected"}).code == 2, "unknown option must fail");
}

void ProjectCodecAndPaths() {
  const fs::path input(u8"-示例.MARKDOWN");
  const fs::path output(u8"转换.JSON");
  Write(input, "\xef\xbb\xbf中文 $x^2$ and ![logo](attachments/logo.png).\n\n```math\na+b\n```\n");
  const auto to_json = Cli({"convert", "--", "-示例.MARKDOWN", "转换.JSON"});
  Require(to_json.code == 0 && to_json.out.empty() && to_json.err.empty(), "project Markdown import failed");
  const auto json = Read(output);
  Require(json.find("huxerui.latex") != std::string::npos && json.find("inline_objects") != std::string::npos &&
              json.find("attachments/logo.png") != std::string::npos && json.find("中文") != std::string::npos,
          "missing formula, inline image, or Unicode text in JSON");

  const auto to_markdown = Cli({"convert", "转换.JSON", "-"});
  if (to_markdown.code != 0 || !to_markdown.err.empty()) {
    throw std::runtime_error("project Markdown export failed: " + to_markdown.err);
  }
  if (to_markdown.out.find("$x^2$") == std::string::npos || to_markdown.out.find("a+b") == std::string::npos ||
      to_markdown.out.find("![logo](<attachments/logo.png>)") == std::string::npos) {
    throw std::runtime_error("unexpected project Markdown output: " + to_markdown.out);
  }
  Require(Cli({"convert", "转换.JSON", "转换.JSON"}).code == 0 && Read(output) == json,
          "same-format conversion failed to replace the destination");
}

void ConversionFailures() {
  const auto unsupported = Cli({"convert", "missing.md", "unknown.txt"});
  Require(unsupported.code == 2 && unsupported.out.empty(), "unsupported suffix must fail before reading");
  Require(Cli({"convert", "missing.md", "-"}).code == 1, "missing file must fail");
  Write("input.md", "---\ntitle: note\n---\n\n# Heading\n");
  Write("output.json", "previous contents");
  const auto strict = Cli({"convert", "input.md", "output.json"});
  Require(strict.code == 1 && strict.out.empty() && strict.err.find("markdown.front_matter") != std::string::npos,
          "strict conversion must report loss in stderr");
  Require(Read("output.json") == "previous contents", "strict conversion damaged the destination");
  const auto lossy = Cli({"convert", "input.md", "output.json", "--lossy"});
  Require(lossy.code == 0 && lossy.out.empty() && lossy.err.find("markdown.front_matter") != std::string::npos &&
              Read("output.json").find("Heading") != std::string::npos,
          "lossy conversion must write output and report its loss");

  fs::create_directory("directory.md");
  const auto failed = Cli({"convert", "output.json", "directory.md", "--lang=en"});
  Require(failed.code == 1 && failed.err.find("cannot write file") != std::string::npos && fs::is_directory("directory.md"),
          "directory destination must fail without replacing the directory");
  for (const auto& entry : fs::directory_iterator(".")) {
    Require(!entry.path().filename().u8string().starts_with(u8".freeide-convert-"), "conversion leaked a staging file");
  }

  const char* argv[]{"FreeIDE", "convert", "output.json", "-", "--lang=en"};
  std::ostream failed_stream(nullptr);
  std::ostringstream err;
  Require(folio::TryHandleCli(5, argv, failed_stream, err) == 1 && err.str().find("cannot write stdout") != std::string::npos,
          "stdout write failure must have nonzero status and a diagnostic");
}
} // namespace

int main() {
  try {
    const TemporaryDirectory temporary;
    GeneralCommands();
    ProjectCodecAndPaths();
    ConversionFailures();
  } catch (const std::exception& failure) {
    std::cerr << failure.what() << '\n';
    return 1;
  }
}
