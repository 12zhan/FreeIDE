#include <huxerui/huxerui.h>
#include <huxerui/testing/ui_test.h>

#include <cmath>
#include <chrono>
#include <thread>
#include <iostream>
#include <stdexcept>

#include "../src/notification_bubble.h"
#include "folio_test_resources.h"

using namespace huxerui;
using namespace huxerui::testing;
using namespace folio;

namespace {
void Check(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
struct Fixture {
  std::shared_ptr<NotificationCenter> center;
  int clicks = 0;
  int details = 0;
};
View Root() {
  const auto fixture = UseService<Fixture>();
  fixture->center = UseService<NotificationCenter>();
  return Column{Button("Underlying action").OnClick([fixture] { ++fixture->clicks; }).Key("underlying"),
      TextField(UseState(TextEditingValue::FromText("Document"))).Key("document"), Spacer().With(Grow())}
      .With(CrossAlign(CrossAxisAlignment::Stretch));
}
std::string Key(NotificationId id) { return "notification-" + std::to_string(id); }
void NotificationFlow(Size viewport, const std::shared_ptr<PlatformResources>& resources) {
  std::shared_ptr<Fixture> fixture;
  const Application app(Root, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        fixture = std::make_shared<Fixture>();
        context.Provide(fixture);
      }}, .window_hooks = {InstallNotificationBubbles}});
  UiTest ui(app, {.viewport = viewport, .resource_provider = resources});
  ui.Find(UiSelector::Key("document")).Tap();
  const auto first = fixture->center->Show({.title = "Plugin installed", .text = "The plugin is ready to use.",
      .details = [fixture] { ++fixture->details; }, .duration = 0});
  ui.Pump();
  Check(ui.Find(UiSelector::Key("document")).One().focused, "Showing a balloon preserves editor focus");
  const auto bounds = ui.Find(UiSelector::Key(Key(first))).One().bounds;
  Check(bounds.x >= 11.0F && bounds.width <= 360.1F && bounds.x + bounds.width <= viewport.width - 11.0F,
        "Balloon stays inside the right margin on desktop and compact screens");
  Check(std::abs(bounds.y + bounds.height - (viewport.height - 12.0F)) < 1.0F,
        "Balloon sits at the bottom right");
  ui.Find(UiSelector::Key("underlying")).Tap();
  Check(fixture->clicks == 1 && ui.Find(UiSelector::Key(Key(first))).Exists(),
        "Outside pointer input reaches underlying content without dismissing the balloon");
  ui.PressKey(Key::Escape);
  Check(ui.Find(UiSelector::Key(Key(first))).Exists(), "Escape does not consume or close notifications");
  ui.Find(UiSelector::Key("notification-details-" + std::to_string(first))).Tap();
  Check(fixture->details == 1, "Details invokes the supplied callback");
  const auto second = fixture->center->Show({.title = "Plugin installed", .duration = 0});
  ui.Pump();
  Check(first != second && ui.Find(UiSelector::Key(Key(first))).Exists() &&
      ui.Find(UiSelector::Key(Key(second))).Exists(), "Identical messages have distinct stable identifiers");
  ui.Find(UiSelector::Key("notification-close-" + std::to_string(first))).Tap();
  Check(!ui.Find(UiSelector::Key(Key(first))).Exists() && ui.Find(UiSelector::Key(Key(second))).Exists(),
        "Closing one message leaves the other intact");
  fixture->center->Dismiss(second);
  ui.Pump();
  const auto timed = fixture->center->Show({.title = "Timed", .duration = 0.1});
  ui.Pump();
  Check(ui.Find(UiSelector::Key(Key(timed))).Exists(), "Timed message initially appears");
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (ui.Find(UiSelector::Key(Key(timed))).Exists() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ui.Pump(20ms);
  }
  Check(!ui.Find(UiSelector::Key(Key(timed))).Exists(), "Timed message dismisses after its own deadline");
  const auto oldest = fixture->center->Show({.title = "Oldest", .duration = 0});
  fixture->center->Show({.title = "Second", .tone = NotificationTone::Warning, .duration = 0});
  const auto middle = fixture->center->Show({.title = "Third", .tone = NotificationTone::Error, .duration = 0});
  const auto newest = fixture->center->Show({.title = "Newest", .duration = 0});
  ui.Pump();
  Check(!ui.Find(UiSelector::Key(Key(oldest))).Exists(), "The stack removes the oldest at its three message limit");
  fixture->center->Dismiss(middle);
  ui.Pump(15s);
  const auto last = ui.Find(UiSelector::Key(Key(newest))).One().bounds;
  Check(std::abs(last.y + last.height - (viewport.height - 12.0F)) < 1.0F,
        "Removing a middle message leaves no bottom gap and persistent messages remain");
}
} // namespace
int main(int argc, char** argv) {
  try {
    Check(argc >= 2, "Expected test resource package");
    const auto resources = std::make_shared<folio::test::PackageResources>(argv[1]);
    NotificationFlow({900, 600}, resources);
    NotificationFlow({320, 600}, resources);
    std::cout << "Notification UI tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
