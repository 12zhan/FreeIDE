#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>
#include <huxerui/testing/ui_test.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

#include "../src/editor_plugins.h"
#include "../src/settings.h"
#include "../src/workbench.h"
#include "folio_test_resources.h"

namespace {
using namespace huxerui;
using namespace huxerui::testing;
using namespace std::chrono_literals;
namespace ce = huxerui::codeeditor;
namespace hpk = huxerui::pluginkit;
namespace fs = std::filesystem;
constexpr auto plugin_id = "freeide.test.native-editor";
constexpr auto settings_id = "freeide.test.native-editor:preferences";

void Check(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

void Wait(UiTest& ui, const std::function<bool()>& predicate, const char* message) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  do {
    ui.Pump(16ms);
    if (predicate()) return;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  std::cerr << "Native test timeout: " << message << '\n';
  Check(false, message);
}

struct TemporaryProfile {
  fs::path path = fs::temp_directory_path() /
      ("freeide-native-plugin-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  TemporaryProfile() { fs::create_directories(path); }
  ~TemporaryProfile() { std::error_code error; fs::remove_all(path, error); }
};

std::string Events(const File& profile) {
  const auto data = fs::path(profile.Path()) / "data";
  if (!fs::exists(data)) return {};
  for (const auto& entry : fs::recursive_directory_iterator(data)) {
    if (entry.path().filename() == "events.log") {
      std::ifstream input(entry.path());
      return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }
  }
  return {};
}

std::size_t Count(const std::string& events, std::string_view event) {
  std::size_t result = 0;
  for (std::size_t offset = 0; (offset = events.find(event, offset)) != std::string::npos; offset += event.size()) ++result;
  return result;
}

void PreparePackage(const File& directory, bool invalid_metadata = false) {
  Check(directory.Child("plugin.so").IsFile(), "The native fixture module was built and staged");
  const nlohmann::json manifest{
      {"schema_version", 1}, {"id", plugin_id}, {"version", "1.0.0"},
      {"target", FREEIDE_PLUGIN_TARGET}, {"execution_modes", {"in_process"}},
      {"cpp_abi", hpk::detail::CppAbi},
      {"extensions", {{{"point", "freeide.editor-extensions"}},
          {{"point", "freeide.settings-pages"}, {"metadata", {
              {"id", "preferences"}, {"title", invalid_metadata ? "Invalid\nTitle" : "Native editor preferences"},
              {"keywords", {"modal", "typing"}}}}},
          {{"point", "freeide.side-panels"}, {"metadata", {
              {"id", "bottom"}, {"title", "Native bottom panel"}, {"side", "bottom"}}}}}},
  };
  Check(directory.Child("plugin.json").WriteString(manifest.dump(2)), "Write the matching native ABI manifest");
}

void MetadataContracts(const hpk::PackageInfo& inspected) {
  Check(inspected.extensions.size() == 3, "Inspect editor, settings, and bottom panel declarations");
  folio::ValidateFilePlugin(inspected);
  const auto reject = [&](nlohmann::json metadata, bool duplicate = false) {
    auto package = inspected;
    package.extensions[1].metadata_json = metadata.dump();
    if (duplicate) package.extensions.push_back(package.extensions[1]);
    bool rejected = false;
    try { folio::ValidateFilePlugin(package); } catch (const std::exception&) { rejected = true; }
    Check(rejected, "Reject invalid or duplicate settings metadata before install");
  };
  reject({{"id", "bad id"}, {"title", "Preferences"}});
  reject({{"id", "preferences"}, {"title", "First\nSecond"}});
  reject({{"id", "preferences"}, {"title", "Preferences"}, {"keywords", {""}}});
  reject({{"id", "preferences"}, {"title", "Preferences"}}, true);
  for (const auto* side : {"left", "right", "bottom", "top", "Bottom", ""}) {
    auto package = inspected;
    package.extensions[2].metadata_json = nlohmann::json{
        {"id", "bottom"}, {"title", "Native bottom panel"}, {"side", side}}.dump();
    bool accepted = true;
    try { folio::ValidateFilePlugin(package); } catch (const std::exception&) { accepted = false; }
    Check(accepted == (std::string_view(side) == "left" || std::string_view(side) == "right" ||
                       std::string_view(side) == "bottom"),
          "Side panel metadata accepts the three declared sides and rejects invalid side values");
  }
}

std::string ShellQuote(std::string_view value) {
  std::string quoted = "'";
  for (const auto c : value) quoted += c == '\'' ? "'\\''" : std::string(1, c);
  return quoted + "'";
}

void Bundle(const File& tool, const File& package, const File& output) {
  const auto command = ShellQuote(tool.Path()) + " bundle " + ShellQuote(package.Path()) +
      " --output " + ShellQuote(output.Path());
  Check(std::system(command.c_str()) == 0, "Create a real native bundle with upstream hpk");
}

Task<void> BundleContracts(std::shared_ptr<hpk::PluginManager> manager, File package, File tool) {
  TemporaryProfile temporary;
  const File root(temporary.path.string());
  const auto bundle = root.Child("native.hpk");
  Bundle(tool, package, bundle);
  const auto inspected = co_await folio::InspectFilePlugin(manager, bundle);
  Check(inspected.approval && inspected.approval->bundle_digest &&
        inspected.target == FREEIDE_PLUGIN_TARGET && inspected.bundle_targets.size() == 1,
        "Native bundle inspection approves its full ZIP and selects the exact host target");
  const auto renamed = root.Child("content-recognized.bin");
  fs::copy_file(bundle.Path(), renamed.Path());
  const auto renamed_inspection = co_await folio::InspectFilePlugin(manager, renamed);
  Check(renamed_inspection.approval == inspected.approval,
        "Bundle recognition uses contents regardless of filename suffix");
  // A ZIP comment changes the exact container while preserving every selected payload byte.
  {
    std::fstream zip(bundle.Path(), std::ios::binary | std::ios::in | std::ios::out);
    zip.seekp(-2, std::ios::end);
    const char comment[] = {1, 0, 'x'};
    zip.write(comment, sizeof(comment));
    Check(static_cast<bool>(zip), "Change only the native ZIP container comment");
  }
  const auto changed = co_await folio::InspectFilePlugin(manager, bundle);
  Check(changed.approval && changed.package.digest == inspected.package.digest &&
        changed.approval->bundle_digest != inspected.approval->bundle_digest,
        "Full bundle approval notices container changes with an unchanged payload");
  bool mismatch = false;
  try {
    co_await manager->InstallPackage(bundle, *inspected.approval, {.mode = hpk::ExecutionMode::InProcess});
  } catch (const hpk::Error& error) { mismatch = error.Code() == hpk::ErrorCode::ApprovalMismatch; }
  Check(mismatch && manager->ListPlugins().empty(), "Reject a changed ZIP before committing installation");

  const auto foreign = root.Child("foreign");
  fs::create_directories(foreign.Path());
  fs::copy_file(package.Child("plugin.so").Path(), foreign.Child("plugin.so").Path());
  PreparePackage(foreign);
  const auto contents = foreign.Child("plugin.json").ReadString();
  Check(contents.Succeeded(), "Read the foreign-target fixture manifest");
  auto manifest = nlohmann::json::parse(contents.Value());
  manifest["target"] = std::string_view(FREEIDE_PLUGIN_TARGET) == "linux-x86_64-gnu" ?
      "linux-aarch64-gnu" : "linux-x86_64-gnu";
  Check(foreign.Child("plugin.json").WriteString(manifest.dump()), "Write the foreign-target fixture");
  const auto foreign_bundle = root.Child("foreign.hpk");
  Bundle(tool, foreign, foreign_bundle);
  bool missing_target = false;
  try { (void)co_await manager->InspectPackage(foreign_bundle); }
  catch (const hpk::Error& error) { missing_target = error.Code() == hpk::ErrorCode::InvalidPackage; }
  Check(missing_target, "Reject a native bundle without the exact host target");
}

struct Fixture {
  explicit Fixture(File directory) : profile(std::move(directory)) {}
  File profile;
  std::shared_ptr<folio::FilePlugins> plugins;
  ce::EditorController first;
  ce::EditorController second;
  ce::Document first_document{"alpha"};
  ce::Document second_document{"bravo"};
  State<bool> editors{false};
  State<bool> settings{false};
  State<bool> bottom{false};
  TaskScope tasks;
  bool initialized = false;
  bool installed = false;
  bool disabled = false;
  std::string failure;
};
Fixture* fixture = nullptr;

[[huxerui::composable]]
View EditorPane(Fixture* state, bool second) {
  return folio::SourceEditorPane(second ? state->second : state->first, {
      .document = second ? state->second_document : state->first_document,
      .language = "text", .filename = second ? "second.txt" : "first.txt",
      .find = UseState(folio::FindPanelState{}), .focus = UseViewHandle(),
      .active = true, .available = true, .read_only = false, .changed = [](std::string) {},
  });
}

[[huxerui::composable]]
View NativeBottom(Fixture* state) {
  const auto mounted = UseState(std::shared_ptr<folio::SidePanelHandle>{});
  Lifecycle([state, mounted] { mounted = state->plugins->CreateSidePanel("freeide.test.native-editor:bottom"); });
  const auto handle = mounted.Get();
  return handle ? View(Scope([handle] { return (*handle)->Content(); })) : View{};
}

[[huxerui::composable]]
View NativeFixture() {
  auto* state = fixture;
  const auto tasks = UseApplicationTaskScope();
  return Column{
      Button("Disable fixture").OnClick([state, tasks] {
        state->plugins->package_work = folio::FilePlugins::PackageWork::Changing;
        tasks.Launch([state]() -> Task<void> {
          try { co_await state->plugins->SetEnabled(plugin_id, false); }
          catch (const std::exception& error) { state->failure = error.what(); }
          state->plugins->package_work = folio::FilePlugins::PackageWork::Idle;
          state->disabled = true;
        });
      }),
      state->editors.Get() ? View(Row{
          EditorPane(state, false).With(Grow()).Key("first-pane"),
          EditorPane(state, true).With(Grow()).Key("second-pane"),
      }.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch))) : View{},
      state->settings.Get() ? folio::PluginSettingsContent(state->plugins, settings_id) : View{},
      state->bottom.Get() && state->plugins->package_work.Get() == folio::FilePlugins::PackageWork::Idle
          ? NativeBottom(state).With(Frame{.height = 96.0F}) : View{},
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

bool InputEnabled(const ce::EditorController& editor) {
  const auto handle = editor.GetSettings();
  const auto settings = handle ? handle->Get() : std::nullopt;
  return settings && settings->text_input_enabled;
}

std::string Text(const ce::EditorController& editor) {
  const auto document = editor.GetDocument();
  Check(document.has_value(), "Editor has a mounted document");
  return document->GetText();
}

void FocusEditor(UiTest& ui, const char* pane) {
  const auto bounds = ui.Find(UiSelector::Key(pane)).Find(UiSelector::Key("source-editor")).One().bounds;
  ui.TapAt({bounds.x + bounds.width / 2, bounds.y + bounds.height / 2});
  ui.Pump();
}

TextInputResultCode SendText(UiTest& ui, TextInputCommandKind kind, std::string text) {
  const auto active = ui.ActiveTextInput();
  const auto result = ui.SendTextInput({active ? active->session_id : TextInputSessionId{1},
      {{.kind = kind, .text = std::move(text)}}});
  ui.Pump();
  return result.result_code;
}

void NativeHost(const File& profile, const File& package, const File& tool, const char* resources) {
  TemporaryProfile bundle_directory;
  const File install_source((bundle_directory.path / "fixture.hpk").string());
  std::unique_ptr<Fixture> owner;
  const Application application(NativeFixture, {
      .show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        owner = std::make_unique<Fixture>(profile);
        fixture = owner.get();
        auto& state = *owner;
        state.tasks = UseApplicationTaskScope();
        state.plugins = std::make_shared<folio::FilePlugins>(profile, state.tasks);
        context.Provide(std::make_shared<folio::SettingsStore>(std::nullopt));
        context.Provide(std::make_shared<folio::EditorPluginService>(folio::EditorPluginService{state.plugins}));
        state.tasks.Launch([state = &state, package, tool, install_source]() -> Task<void> {
          try {
            const auto manager = std::shared_ptr<hpk::PluginManager>(state->plugins, &state->plugins->manager);
            PreparePackage(package, true);
            const auto rejected = co_await manager->InspectPackage(package);
            Check(rejected.verification && !rejected.verification->accepted && !rejected.approval,
                  "Host verifier rejects invalid settings metadata without issuing approval");
            bool rejected_install = false;
            try {
              co_await manager->InstallPackage(package, {.digest = rejected.package.digest},
                  {.mode = hpk::ExecutionMode::InProcess});
            } catch (const hpk::Error& error) {
              rejected_install = error.Code() == hpk::ErrorCode::PackageRejected;
            }
            Check(rejected_install && manager->ListPlugins().empty(),
                  "Installation independently rejects invalid metadata without trusting a supplied digest");
            PreparePackage(package);
            const auto inspected = co_await folio::InspectFilePlugin(manager, package);
            Check(inspected.approval.has_value(), "Validated native package receives a complete approval");
            MetadataContracts(inspected.package);
            co_await BundleContracts(manager, package, tool);
            Bundle(tool, package, install_source);
            co_await state->plugins->Initialize();
          } catch (const std::exception& error) { state->failure = error.what(); }
          state->initialized = true;
        });
      }},
  });
  UiTest ui(application, {.viewport = {1000, 640},
      .resource_provider = std::make_shared<folio::test::PackageResources>(resources)});
  auto& state = *owner;
  Wait(ui, [&] { return state.initialized; }, "Initialize the real plugin manager");
  Check(state.failure.empty() && state.plugins->startup_error.empty(),
        "Initialize native contracts: " + state.failure + state.plugins->startup_error);
  Check(state.plugins->Catalog().empty(), "New profile starts with an empty, ready plugin catalog");
  state.editors = true;
  Wait(ui, [&] {
    return state.first.GetDocument() && state.second.GetDocument() &&
        InputEnabled(state.first) && InputEnabled(state.second);
  }, "Open ordinary editors before any plugin is installed");
  ui.Pump();
  for (const auto* pane : {"first-pane", "second-pane"}) {
    const auto parent = ui.Find(UiSelector::Key(pane));
    const auto bounds = parent.One().bounds;
    const auto editor = parent.Find(UiSelector::Key("source-editor")).One().bounds;
    const auto status = parent.Find(UiSelector::Key("editor-status-bar")).One().bounds;
    const auto language = parent.Find(UiSelector::Key("status-freeide.language")).One().bounds;
    const auto position = parent.Find(UiSelector::Key("status-freeide.position")).One().bounds;
    Check(language.height > 0 && position.height > 0 &&
          language.y >= status.y && position.y >= status.y &&
          language.y + language.height <= status.y + status.height + 0.5F &&
          position.y + position.height <= status.y + status.height + 0.5F,
          "Built-in language and line/column status remain visible before plugin installation");
    Check(bounds.height > 0 && bounds.y + bounds.height <= 640.5F && status.height >= 25.0F &&
          status.y >= editor.y + editor.height - 0.5F &&
          status.y + status.height <= bounds.y + bounds.height + 0.5F &&
          status.y + status.height >= bounds.y + bounds.height - 0.5F,
          "Bottom status bar keeps its minimum height inside the Grow pane and viewport");
  }
  Check(!ui.Find(UiSelector::Key("status-freeide.test.native-editor:mode")).Exists(),
        "Empty catalog mounts contain no plugin status items");
  // Keep the editor and its empty mount alive throughout the catalog change.
  // Installing before mounting cannot catch a stale empty EditorPluginMount.
  const auto catalog_revision = state.plugins->revision.Get();
  state.tasks.Launch([state = &state, package, tool, install_source]() -> Task<void> {
    try {
      const auto manager = std::shared_ptr<hpk::PluginManager>(state->plugins, &state->plugins->manager);
      const auto inspected = co_await folio::InspectFilePlugin(manager, install_source);
      Check(inspected.approval && inspected.approval->bundle_digest,
            "Installation requires the inspected native bundle approval");
      co_await state->plugins->Install(install_source, *inspected.approval, std::nullopt);
      Check(Events(state->profile).empty(), "Catalog and metadata refresh leave native factories lazy");
    } catch (const std::exception& error) { state->failure = error.what(); }
    state->installed = true;
  });
  Wait(ui, [&] { return state.installed; }, "Inspect and install the native package asynchronously");
  Check(state.failure.empty(), "Install the approved native package: " + state.failure);
  Check(state.plugins->ready.Get() && state.plugins->revision.Get() > catalog_revision,
        "Installing refreshes the catalog while it remains ready");
  const auto& panels = state.plugins->SidePanels();
  Check(panels.size() == 1 && panels.front().id == "freeide.test.native-editor:bottom" &&
        panels.front().side == freeide::plugins::SidePanelSide::Bottom,
        "Bottom metadata registers a bottom panel in the native catalog");
  Check(Count(Events(profile), "bottom-create\n") == 0, "Bottom factories remain lazy until mounted");
  const auto& pages = state.plugins->SettingsPages();
  Check(pages.size() == 1 && pages[0].id == settings_id && pages[0].title == "Native editor preferences" &&
        pages[0].keywords == std::vector<std::string>{"modal", "typing"}, "Register settings page metadata");
  Check(!state.plugins->CreateSettingsPage("unknown:page"), "Unknown settings pages do not activate plugins");

  Wait(ui, [&] {
    if (!state.plugins->startup_error.empty()) throw std::runtime_error("Editor activation: " + state.plugins->startup_error);
    return state.first.GetDocument() && state.second.GetDocument() &&
        !InputEnabled(state.first) && !InputEnabled(state.second);
  }, "Attach two native editor extension instances");
  Check(Count(Events(profile), "activate\n") == 1 && Count(Events(profile), "settings-create\n") == 0,
        "Two editor mounts share one activation without creating settings");
  ui.Pump();
  const auto mode_items = ui.Find(UiSelector::Key("status-freeide.test.native-editor:mode"));
  Check(mode_items.Count() == 2 && ui.Find(UiSelector::Text("FIXTURE NORMAL")).Count() == 2,
        "Installing into already-open editors publishes both Normal mode status items");
  const auto initial_attaches = Count(Events(profile), "attach\n");
  for (int i = 0; i < 4; ++i) ui.Pump(16ms);
  Check(initial_attaches == 2 && Count(Events(profile), "attach\n") == initial_attaches,
        "Mount state recomposition does not repeatedly attach plugin instances");
  ui.Find(UiSelector::Key("first-pane")).Find(UiSelector::Key("status-freeide.test.native-editor:mode")).Tap();
  ui.Pump();
  Check(InputEnabled(state.first) && Count(Events(profile), "status-mode-activate\n") == 1,
        "A registered status action invokes the native plugin: input="+std::to_string(InputEnabled(state.first))+" events="+Events(profile));
  ui.Find(UiSelector::Key("first-pane")).Find(UiSelector::Key("status-freeide.test.native-editor:mode")).Tap();
  ui.Pump();
  Check(!InputEnabled(state.first), "Registered status mode returns to Normal");
  FocusEditor(ui, "first-pane");
  Check(state.first.GotoPosition({0, 2}), "Position first editor for modal movement");
  ui.Pump();
  const auto initial = Text(state.first);
  Check(SendText(ui, TextInputCommandKind::CommitText, "blocked") != TextInputResultCode::Ok &&
        SendText(ui, TextInputCommandKind::UpdateComposition, "blocked-ime") != TextInputResultCode::Ok &&
        Text(state.first) == initial && !state.first.IsComposing(), "Normal mode rejects native commit and composition");
  Check(ui.SendKey({.key = Key::Q, .text = "q"}), "Unknown printable Normal keys are consumed");
  ui.Pump();
  Check(Text(state.first) == initial, "Consumed printable keys do not edit the document");
  ui.PressKey(Key::H);
  Check(state.first.GetCursorPosition()->column == 1, "Native extension moves the real editor cursor");
  Check(ui.SendKey({.key = Key::I, .text = "i"}), "Insert mode entry is consumed");
  ui.Pump();
  Check(InputEnabled(state.first) && !InputEnabled(state.second) && Text(state.first) == initial &&
        ui.Find(UiSelector::Text("FIXTURE INSERT")).Count() == 1 &&
        ui.Find(UiSelector::Text("FIXTURE NORMAL")).Count() == 1,
        "Insert entry updates status without inserting i or changing the second editor's Normal mode");
  Check(SendText(ui, TextInputCommandKind::CommitText, "X") == TextInputResultCode::Ok &&
        Text(state.first) == "aXlpha", "Insert typing reaches the native text client exactly once");
  ui.PressKey(Key::Escape);
  Check(!InputEnabled(state.first) && ui.Find(UiSelector::Text("FIXTURE NORMAL")).Count() == 2 &&
        !ui.Find(UiSelector::Text("FIXTURE INSERT")).Exists(),
        "Escape restores Normal mode status and native text admission");
  Check(SendText(ui, TextInputCommandKind::CommitText, "blocked") != TextInputResultCode::Ok,
        "Native text admission closes again after Escape");

  FocusEditor(ui, "second-pane");
  ui.PressKey(Key::I);
  Check(InputEnabled(state.second) && !InputEnabled(state.first), "Second editor owns independent modal state");
  Check(state.second.GotoPosition({0, 0}), "Position second editor");
  Check(SendText(ui, TextInputCommandKind::CommitText, "Y") == TextInputResultCode::Ok &&
        Text(state.second) == "Ybravo" && Text(state.first) == "aXlpha", "Typing stays in the focused editor");
  ui.PressKey(Key::Escape);

  state.plugins->Refresh();
  Wait(ui, [&] { return Count(Events(profile), "attach\n") == initial_attaches + 2; },
       "A later catalog revision replaces both live editor mounts");
  Check(Count(Events(profile), "detach-inert\n") == initial_attaches &&
        Count(Events(profile), "editor-destroy\n") == initial_attaches &&
        Text(state.first) == "aXlpha" && Text(state.second) == "Ybravo" &&
        ui.Find(UiSelector::Text("FIXTURE NORMAL")).Count() == 2,
        "Catalog replacement detaches old sessions exactly once and preserves editor documents");

  state.settings = true;
  Wait(ui, [&] { return ui.Find(UiSelector::Key("fixture-settings-field")).Exists(); }, "Lazily mount native settings view");
  Check(ui.Find(UiSelector::Text("Native fixture settings")).Exists() &&
        Count(Events(profile), "settings-create\n") == 1, "Settings Content comes from a real native SettingsPage");
  ui.Find(UiSelector::Key("fixture-settings-field")).Tap();
  const auto keys_before_settings = Count(Events(profile), "key\n");
  ui.PressKey(Key::I);
  Check(SendText(ui, TextInputCommandKind::CommitText, "i preference") == TextInputResultCode::Ok &&
        ui.Find(UiSelector::Key("fixture-settings-field")).One().value == "i preference",
        "A focused settings text field types normally while both source editors are Normal");
  Check(Count(Events(profile), "key\n") == keys_before_settings && !InputEnabled(state.first) &&
        !InputEnabled(state.second), "Settings input never reaches editor extension key handlers");

  state.bottom = true;
  Wait(ui, [&] { return ui.Find(UiSelector::Key("fixture-bottom-body")).Exists(); },
       "Mount a real native bottom SidePanel view");
  Check(Count(Events(profile), "bottom-create\n") == 1, "Opening the bottom panel creates one native instance");
  const auto attached = Count(Events(profile), "attach\n");
  ui.Find(UiSelector::Text("Disable fixture")).Tap();
  Wait(ui, [&] { return state.disabled; }, "Disable after live views and handles release");
  Check(state.failure.empty(), "Live native disable completes: " + state.failure);
  const auto stopped = Events(profile);
  Check(!ui.Find(UiSelector::Key("fixture-settings-field")).Exists(), "Changing package work unmounts native settings");
  Check(Count(stopped, "detach-inert\n") == attached && stopped.find("detach-live-session") == std::string::npos,
        "Every native editor detaches after its host session becomes inert");
  Check(!ui.Find(UiSelector::Key("fixture-bottom-body")).Exists() &&
        Count(stopped, "bottom-destroy\n") == 1 &&
        stopped.find("bottom-destroy\n") < stopped.find("deactivate\n"),
        "Native bottom content and handle release before package deactivation");
  Check(stopped.find("settings-destroy\n") < stopped.find("deactivate\n") &&
        stopped.rfind("editor-destroy\n") < stopped.find("deactivate\n"),
        "All native views and editor handles are destroyed before deactivation");
  Check(InputEnabled(state.first) && InputEnabled(state.second) && state.plugins->SettingsPages().empty() &&
        state.plugins->CreateEditorExtensions().empty() && !state.plugins->CreateSettingsPage(settings_id),
        "Disabled plugin restores ordinary input and removes its factories");
  FocusEditor(ui, "first-pane");
  Check(state.first.GotoPosition({0, 0}), "Position ordinary editor after plugin disable");
  Check(SendText(ui, TextInputCommandKind::CommitText, "Z") == TextInputResultCode::Ok &&
        Text(state.first) == "ZaXlpha", "Typing continues in the same editor after native plugin disable");
  ui.PressKey(Key::I);
  ui.Pump();
  Check(Events(profile) == stopped, "No extension callbacks run after native deactivation");
  fixture = nullptr;
}
} // namespace

int main(int argc, char** argv) {
  try {
    Check(argc == 4, "Pass resources, the built native fixture package directory, and upstream hpk");
    TemporaryProfile temporary;
    const File package(argv[2]);
    NativeHost(File(temporary.path.string()), package, File(argv[3]), argv[1]);
    std::cout << "Native desktop plugin integration passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
