#include <huxerui/huxerui.h>
#include <huxerui/testing/ui_test.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>

#include "../src/settings.h"
#include "../src/status_bar.h"
#include "folio_test_resources.h"

using namespace huxerui;
using namespace huxerui::testing;
using namespace folio;
using namespace std::chrono_literals;

namespace {
void Check(bool condition, std::string message) {
  if (!condition) throw std::runtime_error(std::move(message));
}
Point Center(Rect bounds) {
  return {bounds.x + bounds.width / 2.0F, bounds.y + bounds.height / 2.0F};
}
struct FixtureState {
  std::map<std::string, int> calls;
  std::optional<File> directory;
  StatusBarSettings saved;
};
View StatusFixture() {
  const auto state = UseService<FixtureState>();
  std::vector<StatusBarEntry> entries;
  const auto add = [&](std::string id, std::string text, bool right, int priority, bool enabled = true) {
    entries.push_back({.id = id, .text = std::move(text), .right = right,
        .priority = priority, .enabled = enabled,
        .activate = [state, id] { ++state->calls[id]; }});
  };
  // Deliberately unsorted input also verifies stable ordering for equal priorities.
  add("left-low", "Left low", false, 1);
  add("right-low", "Right low", true, 1);
  add("left-high", "Left high", false, 10);
  add("right-high", "Right high", true, 10);
  add("left-peer", "Left peer", false, 10);
  add("right-disabled", "Right disabled", true, 0, false);
  return Column{
      Button("Reload saved settings").OnClick([state] {
        state->saved = SettingsStore(state->directory).Get().status_bar;
      }).Key("editor-toolbar"),
      Text("Source document").With(Grow()).Key("source-document"),
      EditorStatusBar(std::move(entries)),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}
Rect Item(UiTest& ui, std::string id) {
  return ui.FindSemantics(UiSemanticSelector::Identifier("status-" + id)).One().bounds;
}
void RightClick(UiTest& ui, Point point) {
  ui.SendPointer({.type = PointerEventType::Down, .pointer_id = 7, .position = point,
      .device_kind = PointerDeviceKind::Mouse, .changed_button = PointerButton::Secondary,
      .pressed_buttons = PointerButton::Secondary});
  ui.Pump();
  ui.SendPointer({.type = PointerEventType::Up, .pointer_id = 7, .position = point,
      .device_kind = PointerDeviceKind::Mouse, .changed_button = PointerButton::Secondary});
  ui.Pump(300ms);
}
void Choose(UiTest& ui, std::string text) {
  ui.Find(UiSelector::Text(std::move(text))).Tap();
  ui.Pump(300ms);
}
void Submenu(UiTest& ui, std::string text) {
  ui.Find(UiSelector::Text(std::move(text))).Tap();
  ui.Pump(300ms);
}
void StatusFlow(const File& directory, const std::shared_ptr<PlatformResources>& resources) {
  std::shared_ptr<SettingsStore> settings;
  std::shared_ptr<FixtureState> state;
  const Application app(StatusFixture, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        settings = std::make_shared<SettingsStore>(directory);
        state = std::make_shared<FixtureState>();
        state->directory = directory;
        context.Provide(settings);
        context.Provide(state);
      }}});
  UiTest ui(app, {.viewport = {900, 500}, .resource_provider = resources});
  const auto bar = ui.Find(UiSelector::Key("editor-status-bar")).One().bounds;
  const auto document = ui.Find(UiSelector::Key("source-document")).One().bounds;
  Check(bar.y >= document.y + document.height - 0.1F && bar.y + bar.height >= 499.0F,
        "The status bar follows the source document at the bottom of the editor fixture");
  Check(Item(ui, "left-high").x < Item(ui, "left-peer").x &&
            Item(ui, "left-peer").x < Item(ui, "left-low").x,
        "Left entries use descending priority and preserve equal-priority input order");
  Check(Item(ui, "right-high").x < Item(ui, "right-low").x &&
            Item(ui, "left-low").x < 450 && Item(ui, "right-high").x > 450,
        "Default side and priority place entries in separate left and right groups");
  ui.TapAt(Center(Item(ui, "left-high")));
  Check(state->calls["left-high"] == 1 && state->calls["right-high"] == 0,
        "A visible entry invokes only its own callback");

  auto value = settings->Get();
  value.status_bar.left_limit = value.status_bar.right_limit = 2;
  settings->Set(value);
  ui.Pump();
  Check(!ui.FindSemantics(UiSemanticSelector::Identifier("status-left-low")).Exists() &&
            !ui.FindSemantics(UiSemanticSelector::Identifier("status-right-disabled")).Exists() &&
            ui.Find(UiSelector::Key("status-more-left")).Exists() &&
            ui.Find(UiSelector::Key("status-more-right")).Exists(),
        "A limit of two applies independently to both sides and exposes both overflow menus");
  ui.Find(UiSelector::Key("status-more-left")).Tap();
  ui.Pump(300ms);
  Choose(ui, "Left low");
  Check(state->calls["left-low"] == 1 && state->calls["left-high"] == 1 && state->calls["right-low"] == 0,
        "Selecting overflow invokes the correct hidden entry callback");
  ui.Find(UiSelector::Key("status-more-right")).Tap();
  ui.Pump(300ms);
  Check(ui.FindSemantics(UiSemanticSelector::AllOf(UiSemanticSelector::Label("Right disabled"),
            UiSemanticSelector::Enabled(false))).Exists(),
        "A disabled overflow action is exposed as disabled");
  ui.TapAt({450, 100});
  ui.Pump(300ms);

  RightClick(ui, Center(Item(ui, "left-high")));
  Choose(ui, "Move to right");
  Check(settings->Get().status_bar.positions.at("left-high") == "right" &&
            Item(ui, "left-high").x > 450 && Item(ui, "left-peer").x < 450,
        "Right-click Move to right changes the live group and stores the stable item ID");
  Choose(ui, "Reload saved settings");
  Check(!settings->SaveFailed() && state->saved.positions.at("left-high") == "right",
        "The moved position survives loading a new SettingsStore");
  RightClick(ui, Center(Item(ui, "left-high")));
  Choose(ui, "Restore default position");
  Check(!settings->Get().status_bar.positions.contains("left-high") && Item(ui, "left-high").x < 450,
        "Restore default removes the override and returns to the declared side");
  RightClick(ui, Center(Item(ui, "left-peer")));
  Choose(ui, "Hide");
  Check(settings->Get().status_bar.positions.at("left-peer") == "hidden" &&
            !ui.FindSemantics(UiSemanticSelector::Identifier("status-left-peer")).Exists(),
        "Hide removes the entry from the bar");
  Choose(ui, "Reload saved settings");
  Check(state->saved.positions.at("left-peer") == "hidden",
        "Hidden positions persist to disk");

  const auto background = Point{450, bar.y + bar.height / 2.0F};
  RightClick(ui, background);
  Choose(ui, "Restore all positions");
  Check(settings->Get().status_bar.positions.empty() &&
            ui.FindSemantics(UiSemanticSelector::Identifier("status-left-peer")).Exists(),
        "The bar menu restores hidden entries and clears all position overrides");
  RightClick(ui, background);
  Submenu(ui, "Left visible count");
  Choose(ui, "0");
  Check(settings->Get().status_bar.left_limit == 0 && settings->Get().status_bar.right_limit == 2 &&
            !ui.FindSemantics(UiSemanticSelector::Identifier("status-left-high")).Exists() &&
            ui.Find(UiSelector::Key("status-more-left")).Exists() &&
            ui.FindSemantics(UiSemanticSelector::Identifier("status-right-high")).Exists(),
        "The count-zero menu choice keeps all left entries accessible through overflow without changing the right count");
  ui.Find(UiSelector::Key("status-more-left")).Tap();
  ui.Pump(300ms);
  Choose(ui, "Left high");
  Check(state->calls["left-high"] == 2 && state->calls["left-low"] == 1,
        "Count-zero overflow still invokes the selected entry callback");
  Choose(ui, "Reload saved settings");
  const auto restored = state->saved;
  Check(restored.left_limit == 0 && restored.right_limit == 2 && restored.positions.empty(),
        "Visible counts and reset positions survive reopening settings");
}
struct ActionsFixtureState {
  State<bool> enabled{true};
  int direct_calls = 0;
  int enable_calls = 0;
  int disable_calls = 0;
  int unavailable_calls = 0;
};
View ActionsFixture() {
  const auto state = UseService<ActionsFixtureState>();
  const bool enabled = state->enabled.Get();
  StatusBarEntry vim{
      .id = "vim", .text = enabled ? "Vim enabled" : "Vim disabled",
      .activate = [state] { ++state->direct_calls; },
      .actions = {
          {.id = "enable", .text = "Enable Vim", .checked = enabled,
           .activate = [state] { ++state->enable_calls; state->enabled = true; }},
          {.id = "disable", .text = "Disable Vim", .checked = !enabled,
           .activate = [state] { ++state->disable_calls; state->enabled = false; }},
          {.id = "unavailable", .text = "Unavailable Vim action", .enabled = false,
           .activate = [state] { ++state->unavailable_calls; }},
      }};
  return Column{
      Text("Source document").With(Grow()),
      EditorStatusBar({std::move(vim)}),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}
void CheckActionChoices(UiTest& ui, bool enabled) {
  const auto checked = [&](const char* label, bool expected) {
    return ui.FindSemantics(UiSemanticSelector::AllOf(
        UiSemanticSelector::Label(label), UiSemanticSelector::Checked(
            expected ? SemanticCheckedState::Checked : SemanticCheckedState::Unchecked))).Exists();
  };
  Check(checked("Enable Vim", enabled) && checked("Disable Vim", !enabled),
        "Action choices publish checked and unchecked state matching the current mode");
  Check(ui.FindSemantics(UiSemanticSelector::AllOf(
            UiSemanticSelector::Label("Unavailable Vim action"), UiSemanticSelector::Enabled(false))).Exists(),
        "An unavailable action choice publishes disabled semantics");
}
void ActionsFlow(const std::shared_ptr<PlatformResources>& resources) {
  std::shared_ptr<SettingsStore> settings;
  std::shared_ptr<ActionsFixtureState> state;
  const Application app(ActionsFixture, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        settings = std::make_shared<SettingsStore>(std::nullopt);
        state = std::make_shared<ActionsFixtureState>();
        context.Provide(settings);
        context.Provide(state);
      }}});
  UiTest ui(app, {.viewport = {900, 500}, .resource_provider = resources});
  ui.TapAt(Center(Item(ui, "vim")));
  ui.Pump(300ms);
  Check(state->direct_calls == 0 && state->enable_calls == 0 && state->disable_calls == 0,
        "Clicking a status entry with choices opens its menu without invoking any callback");
  CheckActionChoices(ui, true);
  ui.TapAt(Center(ui.Find(UiSelector::Text("Unavailable Vim action")).One().bounds));
  ui.Pump(300ms);
  Check(state->unavailable_calls == 0 && state->enabled.Get(),
        "Tapping a disabled action cannot invoke its callback or change the mode");
  // Dismiss and reopen so choice activation does not depend on disabled-menu dismissal policy.
  ui.TapAt({450, 100});
  ui.Pump(300ms);
  ui.TapAt(Center(Item(ui, "vim")));
  ui.Pump(300ms);
  Choose(ui, "Disable Vim");
  Check(state->disable_calls == 1 && state->enable_calls == 0 && state->direct_calls == 0 &&
            ui.Find(UiSelector::Text("Vim disabled")).Exists(),
        "The selected visible action invokes its own callback and updates the rendered status label");
  ui.TapAt(Center(Item(ui, "vim")));
  ui.Pump(300ms);
  CheckActionChoices(ui, false);
  ui.TapAt({450, 100});
  ui.Pump(300ms);

  auto preferences = settings->Get();
  preferences.status_bar.left_limit = 0;
  settings->Set(preferences);
  ui.Pump();
  Check(!ui.FindSemantics(UiSemanticSelector::Identifier("status-vim")).Exists(),
        "The actions entry moves into overflow at visible count zero");
  ui.Find(UiSelector::Key("status-more-left")).Tap();
  ui.Pump(300ms);
  Submenu(ui, "Vim disabled");
  Check(state->direct_calls == 0 && state->disable_calls == 1,
        "Opening the overflow action submenu does not invoke the entry callback");
  CheckActionChoices(ui, false);
  ui.TapAt(Center(ui.Find(UiSelector::Text("Unavailable Vim action")).One().bounds));
  ui.Pump(300ms);
  Check(state->unavailable_calls == 0 && !state->enabled.Get(),
        "Disabled choices remain inert inside the overflow submenu");
  ui.TapAt({450, 100});
  ui.Pump(300ms);
  ui.Find(UiSelector::Key("status-more-left")).Tap();
  ui.Pump(300ms);
  Submenu(ui, "Vim disabled");
  Choose(ui, "Enable Vim");
  Check(state->enable_calls == 1 && state->disable_calls == 1 && state->direct_calls == 0 && state->enabled.Get(),
        "An overflow action invokes the selected callback and updates the live mode");
  ui.Find(UiSelector::Key("status-more-left")).Tap();
  ui.Pump(300ms);
  Check(ui.Find(UiSelector::Text("Vim enabled")).Exists() && !ui.Find(UiSelector::Text("Vim disabled")).Exists(),
        "Reopening overflow shows the updated status label");
  Submenu(ui, "Vim enabled");
  CheckActionChoices(ui, true);
}
} // namespace

int main(int argc, char** argv) {
  try {
    Check(argc == 2, "The application resource package path is required");
    const auto directory = File(std::filesystem::temp_directory_path().u8string()).Child(
        "folio-status-bar-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto resources = std::make_shared<folio::test::PackageResources>(argv[1]);
    StatusFlow(directory, resources);
    ActionsFlow(resources);
    std::cout << "Status bar UI tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
