#include <huxerui/huxerui.h>
#include <huxerui/testing/ui_test.h>

#include "../plugins/terminal/terminal_plugin.h"
#include "../plugin-sdk/freeide_project.h"
#include "../plugin-sdk/freeide_tool_focus.h"
#include "../plugin-sdk/freeide_terminal_preferences.h"
#include "folio_test_resources.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

using namespace huxerui;
using namespace huxerui::testing;
using namespace freeide::plugins;
using namespace std::chrono_literals;

namespace {
void Check(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

// This suite deliberately selects an absolute real shell, independent of the
// developer's login shell and startup configuration.
struct ShellEnvironment {
  std::optional<std::string> previous;
  ShellEnvironment() {
    if (const auto* value = std::getenv("SHELL")) previous = value;
    Check(setenv("SHELL", "/bin/sh", 1) == 0, "Set the test shell");
  }
  ~ShellEnvironment() {
    if (previous) setenv("SHELL", previous->c_str(), 1);
    else unsetenv("SHELL");
  }
};

struct Directories {
  std::filesystem::path root;
  std::filesystem::path first;
  std::filesystem::path second;
  Directories() {
    const auto base = std::filesystem::temp_directory_path();
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
      root = base / ("freeide-builtin-terminal-" + std::to_string(
          std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(attempt));
      if (std::filesystem::create_directory(root)) break;
      root.clear();
    }
    Check(!root.empty(), "Create a unique temporary project root");
    first = root / "first-project";
    second = root / "second-project";
    std::filesystem::create_directory(first);
    std::filesystem::create_directory(second);
  }
  ~Directories() {
    // Only remove these three known empty directories; shell commands never
    // create files. In particular, cleanup cannot recursively remove a project.
    std::error_code error;
    std::filesystem::remove(first, error);
    std::filesystem::remove(second, error);
    std::filesystem::remove(root, error);
  }
};

ProjectContext Project(const std::filesystem::path& path) {
  return {.id = path.filename().string(), .name = path.filename().string(),
      .local_directory = File(path.string())};
}

struct Fixture {
  std::shared_ptr<ToolWindow> tool;
  TaskScope tasks;
  State<bool> visible{true};
  State<ProjectContext> project{ProjectContext{}};
  State<TerminalPreferences> preferences{TerminalPreferences::Default()};
  State<ThemeSpec> theme{ThemeSpec::Default()};
  ProjectContext next_project;
  std::function<void()> close;
  bool terminal_focused = false;
  bool closed = false;
  std::exception_ptr close_error;
};

// Only the test application owns services. Construction happens in its hook,
// and tool creation/replacement happens outside composition.
View Root() {
  return Scope([]() -> View {
    const auto state = UseService<Fixture>();
    const auto project = state->project.Get();
    return Theme(ThemeDefinition(state->theme.Get()), Column{
        Row{
            Button(state->visible.Get() ? "Hide terminal" : "Show terminal")
                .OnClick([state] { state->visible = !state->visible.Get(); }).Key("toggle-tool"),
            Button("Bind project").OnClick([state] { state->project = state->next_project; }).Key("bind-project"),
            Button("Close owned tool").OnClick([state] { state->close(); }).Key("close-tool"),
            Button("Replace owned tool").OnClick([state] {
              Check(!state->visible.Get() && state->closed, "Replace only an unmounted, closed tool");
              const auto previous = state->tool;
              state->tool = CreateTerminalTool();
              Check(previous != state->tool, "Factory returns an independent owned tool");
            }).Key("replace-tool"),
        },
        state->visible.Get()
            ? ProvideEnvironment(state->preferences.Get(), ProvideEnvironment(project, ProvideEnvironment(ToolFocusContext{
                  .changed = [state](bool focused) { state->terminal_focused = focused; }, .identity = state.get()},
                  Scope([state] { return state->tool->Content(); }).With(Grow()))))
            : View(Text("Tool hidden").With(Grow())),
    }.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)));
  });
}

void Wait(UiTest& ui, const std::function<bool()>& condition, const std::string& message) {
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  while (!condition()) {
    Check(std::chrono::steady_clock::now() < deadline, message + "\n" + ui.CaptureSnapshot().ToString());
    std::this_thread::sleep_for(5ms);
    ui.Pump(5ms);
  }
}

bool Row(UiTest& ui, const std::string& text) {
  // Lib-Terminal publishes its actual grid rows as virtual Text semantics.
  // Exact matches keep echoed command text from satisfying output assertions.
  return ui.FindSemantics(UiSemanticSelector::Label(text)).Exists();
}

std::size_t Tabs(UiTest& ui) {
  return ui.FindSemantics(UiSemanticSelector::Role(SemanticRole::Tab)).Count();
}

void FocusTerminal(UiTest& ui) {
  const auto bounds = ui.FindSemantics(UiSemanticSelector::Label("Terminal")).One().bounds;
  ui.TapAt({bounds.x + bounds.width / 2, bounds.y + bounds.height / 2});
  Check(ui.ActiveTextInput().has_value(), "The real terminal owns text input");
}

void Commit(UiTest& ui, std::string text) {
  const auto input = ui.ActiveTextInput();
  Check(input.has_value(), "Terminal has a text-input session before typing");
  const auto result = ui.SendTextInput({input->session_id, {{
      .kind = TextInputCommandKind::CommitText, .text = std::move(text),
  }}});
  Check(result.result_code == TextInputResultCode::Ok, "Terminal accepts text through the input protocol");
  ui.Pump();
}

void Command(UiTest& ui, std::string text) {
  FocusTerminal(ui);
  Commit(ui, std::move(text));
  ui.PressKey(Key::Enter);
}

void TapSemantic(UiTest& ui, UiSemanticSelector selector) {
  const auto bounds = ui.FindSemantics(std::move(selector)).One().bounds;
  ui.TapAt({bounds.x + bounds.width / 2, bounds.y + bounds.height / 2});
}

void NewTerminal(UiTest& ui, std::size_t count) {
  TapSemantic(ui, UiSemanticSelector::Identifier("terminal-new"));
  Wait(ui, [&] {
    return Tabs(ui) == count && ui.FindSemantics(UiSemanticSelector::Label("Terminal")).Exists();
  }, "New Terminal creates a real ready terminal");
}

void Select(UiTest& ui, const char* title) {
  TapSemantic(ui, UiSemanticSelector::AllOf(UiSemanticSelector::Role(SemanticRole::Tab),
      UiSemanticSelector::Label(title)));
  Check(ui.FindSemantics(UiSemanticSelector::AllOf(UiSemanticSelector::Role(SemanticRole::Tab),
      UiSemanticSelector::Label(title), UiSemanticSelector::Selected(true))).Exists(),
      "Click selects the requested terminal tab");
}

void AwaitCloseAsync(UiTest& ui, const std::shared_ptr<Fixture>& state) {
  state->closed = false;
  state->close_error = {};
  // This is the same ownership order as a workbench owner: await the actual
  // tool's public task on the application scope, then unmount/release it.
  ui.Find(UiSelector::Key("close-tool")).Tap();
  Wait(ui, [&] { return state->closed; }, "Await owned builtin tool cleanup before unmount");
  if (state->close_error) std::rethrow_exception(state->close_error);
  Check(Tabs(ui) == 0 && !ui.FindSemantics(UiSemanticSelector::Label("Terminal")).Exists(),
      "Awaited CloseAsync removes every owned session");
}

// Lib-Terminal batches its cell text after the full viewport background rectangle.
// Isolate that real draw output so host buttons cannot satisfy color/font checks.
std::string TerminalPaint(UiTest& ui) {
  const auto snapshot = ui.CaptureSnapshot().ToString();
  const auto text = snapshot.find("text-runs {");
  Check(text != std::string::npos, "Terminal records actual cell text draw operations");
  const auto background = snapshot.rfind("rect {", text);
  Check(background != std::string::npos, "Terminal paints its viewport background before cell text");
  auto paint = snapshot.substr(background);
  std::erase_if(paint, [](char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; });
  return paint;
}

std::string ShellPid(UiTest& ui) {
  for (const auto& node : ui.FindSemantics(UiSemanticSelector::Role(SemanticRole::Text)).All())
    if (node.label.starts_with("PID:")) return node.label.substr(4);
  return {};
}

void BuiltinFlow(const std::shared_ptr<PlatformResources>& resources) {
  ShellEnvironment shell;
  Directories directories;
  std::shared_ptr<Fixture> state;
  const Application app(Root, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        state = std::make_shared<Fixture>();
        state->tool = CreateTerminalTool();
        state->tasks = UseApplicationTaskScope();
        state->project = Project(directories.first);
        state->close = [weak = std::weak_ptr(state)] {
          const auto owner = weak.lock();
          owner->tasks.Launch([owner, tool = owner->tool]() -> Task<void> {
            try { co_await tool->CloseAsync(); }
            catch (...) { owner->close_error = std::current_exception(); }
            owner->closed = true;
          });
        };
        context.Provide(state);
      }}});
  UiTest ui(app, {.viewport = {1100, 650}, .resource_provider = resources});
  try {
    Check(!state->terminal_focused, "An idle tool does not claim terminal keyboard focus");
    Check(Tabs(ui) == 0 && !ui.FindSemantics(UiSemanticSelector::Label("Terminal")).Exists() &&
        ui.Find(UiSelector::Text("Select New Terminal to start a session.")).Exists(),
        "The builtin starts idle without creating a terminal session");
    ui.Pump(100ms);
    Check(Tabs(ui) == 0, "Pumping an idle tool does not launch a shell");
    NewTerminal(ui, 1);
    FocusTerminal(ui);
    Check(state->terminal_focused, "Terminal focus is reported to the workbench shortcut owner");
    Command(ui, "printf '\\nBUILTIN_READY\\n'; pwd; BUILTIN_VALUE=retained; printf 'PID:%s\\n' \"$$\"");
    Wait(ui, [&] { return Row(ui, "BUILTIN_READY") && Row(ui, directories.first.string()); },
        "Real /bin/sh produces output in the bound project directory");
    Check(ui.CaptureSnapshot().ToString().find("BUILTIN_READY") != std::string::npos,
        "Captured render/semantic output includes the real shell result");

    Wait(ui, [&] { return !ShellPid(ui).empty(); }, "Capture the original real shell PID");
    const auto pid = ShellPid(ui);
    const auto initial_paint = TerminalPaint(ui);
    const auto initial_row_height = ui.FindSemantics(UiSemanticSelector::Label("BUILTIN_READY")).One().bounds.height;
    Check(initial_paint.find("family_kind=1family=\"\"size=14.000000") != std::string::npos,
        "Default preferences request explicit 14-unit system monospace in terminal cell paint");

    // Inspect the actual terminal Canvas paint, not a copy of preference values.
    auto theme = state->theme.Get();
    theme.colors.surface_container_low = {0.125F, 0.25F, 0.375F, 1.0F};
    theme.colors.on_surface = {0.75F, 0.625F, 0.5F, 1.0F};
    theme.colors.primary = {0.875F, 0.25F, 0.5F, 1.0F};
    state->theme = theme;
    ui.Pump();
    auto paint = TerminalPaint(ui);
    Check(paint != initial_paint && paint.find("color{red=0.125000green=0.250000blue=0.375000alpha=1.000000}") != std::string::npos,
        "Theme change repaints the existing terminal with the bottom panel surface_container_low");
    Check(paint.find("foreground{red=0.750000green=0.625000blue=0.500000alpha=1.000000}") != std::string::npos,
        "Existing terminal cells repaint with the new on_surface foreground");
    Check(ShellPid(ui) == pid && Tabs(ui) == 1, "Theme changes retain the original terminal output and tab");
    Command(ui, "printf '\\nTHEME:%s:%s\\n' \"$$\" \"$BUILTIN_VALUE\"");
    Wait(ui, [&] { return Row(ui, "THEME:" + pid + ":retained"); },
        "A real theme change preserves the same PTY process and shell variable");

    auto preferences = state->preferences.Get();
    preferences.font_size = 18;
    preferences.font_family = "DejaVu Sans Mono";
    preferences.follow_theme = false;
    state->preferences = preferences;
    ui.Pump();
    paint = TerminalPaint(ui);
    Check(paint.find("family=\"DejaVuSansMono\"size=18.000000") != std::string::npos,
        "Live font family and size reach the terminal text draw operations");
    Check(ui.FindSemantics(UiSemanticSelector::Label("BUILTIN_READY")).One().bounds.height > initial_row_height,
        "Changing font size changes actual terminal row metrics");
    Check(paint.find("color{red=0.117647green=0.117647blue=0.117647alpha=1.000000}") != std::string::npos &&
        paint.find("foreground{red=0.831373green=0.831373blue=0.831373alpha=1.000000}") != std::string::npos,
        "Disabling theme following paints the documented fixed dark background and text");
    theme.colors.surface_container_low = {0.5F, 0.375F, 0.25F, 1.0F};
    theme.colors.on_surface = {0.25F, 0.5F, 0.75F, 1.0F};
    state->theme = theme;
    ui.Pump();
    paint = TerminalPaint(ui);
    Check(paint.find("color{red=0.117647green=0.117647blue=0.117647alpha=1.000000}") != std::string::npos &&
        paint.find("foreground{red=0.831373green=0.831373blue=0.831373alpha=1.000000}") != std::string::npos,
        "Fixed dark terminal colors survive another application theme change");
    Command(ui, "printf '\\nFONT:%s:%s\\n' \"$$\" \"$BUILTIN_VALUE\"");
    Wait(ui, [&] { return Row(ui, "FONT:" + pid + ":retained"); },
        "Changing font family, size and color mode preserves the PTY and its shell state");
    state->preferences = TerminalPreferences::Default();
    ui.Pump();

    // Rebinding the project affects only subsequent launches.
    state->next_project = Project(directories.second);
    ui.Find(UiSelector::Key("bind-project")).Tap();
    Check(!state->terminal_focused, "Focusing a host button returns keyboard shortcuts to the workbench");
    NewTerminal(ui, 2);
    Command(ui, "printf '\\nSECOND_READY\\n'; pwd; printf 'VALUE:%s\\n' \"${BUILTIN_VALUE-unset}\"");
    Wait(ui, [&] { return Row(ui, "SECOND_READY") && Row(ui, directories.second.string()) && Row(ui, "VALUE:unset"); },
        "A second tab gets the new project directory and an independent native shell");
    Check(!Row(ui, "BUILTIN_READY"), "The second tab does not show the first session's output");

    Select(ui, "Terminal 1");
    Check(Row(ui, "BUILTIN_READY"), "Switching tabs retains the first terminal grid");
    Command(ui, "printf '\\nFIRST_STILL:%s\\n' \"$BUILTIN_VALUE\"; pwd");
    Wait(ui, [&] { return Row(ui, "FIRST_STILL:retained") && Row(ui, directories.first.string()); },
        "Existing tab keeps its native shell variables and original working directory");
    FocusTerminal(ui);
    Commit(ui, "printf '\\nDRAFT_SURVIVED:%s\\n' \"$BUILTIN_VALUE\"");
    ui.Find(UiSelector::Key("toggle-tool")).Tap();
    Check(!ui.Find(UiSelector::Key("builtin-terminal")).Exists(), "Hide unmounts tool content");
    Check(!state->terminal_focused, "Hiding the terminal clears the workbench focus report");
    ui.Pump(100ms);
    ui.Find(UiSelector::Key("toggle-tool")).Tap();
    Check(Tabs(ui) == 2 && Row(ui, "BUILTIN_READY"), "Show restores tabs and previously rendered output");
    FocusTerminal(ui);
    ui.PressKey(Key::Enter);
    Wait(ui, [&] { return Row(ui, "DRAFT_SURVIVED:retained"); },
        "An unsubmitted draft and its original native shell survive hide/show");

    // A shell builtin read blocks safely without spawning another executable.
    Command(ui, "printf '\\nINTERRUPT_READY\\n'; read -r BUILTIN_BLOCKED");
    Wait(ui, [&] { return Row(ui, "INTERRUPT_READY"); }, "Start a safely interruptible real shell command");
    ui.PressKey(Key::C, {.control = true});
    Command(ui, "printf '\\nINTERRUPT_DONE\\n'");
    Wait(ui, [&] { return Row(ui, "INTERRUPT_DONE"); }, "Ctrl+C interrupts the blocked shell and accepts another command");
    Check(Tabs(ui) == 2, "Ctrl+C does not close unrelated terminal tabs");

    Select(ui, "Terminal 2");
    Command(ui, "exit 7");
    Wait(ui, [&] { return ui.Find(UiSelector::Text("Exited (7)")).Exists(); },
        "The builtin exposes the real process exit status");
    TapSemantic(ui, UiSemanticSelector::Label("Close Terminal 2"));
    Wait(ui, [&] { return Tabs(ui) == 1; }, "Close removes only the exited tab");
    Check(Row(ui, "DRAFT_SURVIVED:retained"), "Closing a tab selects and preserves the remaining session");

    // Include an in-flight launch in shutdown; CloseAsync must drain it too.
    TapSemantic(ui, UiSemanticSelector::Identifier("terminal-new"));
    AwaitCloseAsync(ui, state);
    AwaitCloseAsync(ui, state); // Repeated owner cleanup is safe.
    ui.Find(UiSelector::Key("toggle-tool")).Tap();
    ui.Find(UiSelector::Key("replace-tool")).Tap();
    ui.Find(UiSelector::Key("toggle-tool")).Tap();
    Check(Tabs(ui) == 0 && ui.Find(UiSelector::Text("Select New Terminal to start a session.")).Exists(),
        "A new factory instance has a fresh model after the previous owner shuts down");
    NewTerminal(ui, 1);
    Check(ui.FindSemantics(UiSemanticSelector::AllOf(UiSemanticSelector::Role(SemanticRole::Tab),
        UiSemanticSelector::Label("Terminal 1"))).Exists(), "Fresh models restart their own tab IDs");
    Command(ui, "printf '\\nFRESH:%s\\n' \"${BUILTIN_VALUE-unset}\"");
    Wait(ui, [&] { return Row(ui, "FRESH:unset"); }, "The new factory instance owns a separate native process");
    AwaitCloseAsync(ui, state);
    ui.Find(UiSelector::Key("toggle-tool")).Tap();
    state->tool.reset();
  } catch (...) {
    const auto failure = std::current_exception();
    try { if (state->tool) AwaitCloseAsync(ui, state); } catch (...) {}
    std::rethrow_exception(failure);
  }
}
} // namespace

int main(int argc, char** argv) {
  try {
    Check(argc == 2, "Expected the test resource package");
    BuiltinFlow(std::make_shared<folio::test::PackageResources>(argv[1]));
    std::cout << "Builtin terminal factory integration tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
