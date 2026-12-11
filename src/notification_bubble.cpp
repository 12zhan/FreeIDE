#include "notification_bubble.h"

#include <huxerui/huxerui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "app_resources.h"

using namespace huxerui;

namespace folio {
namespace l10n = app::strings;
namespace {
struct Entry {
  NotificationId id;
  NotificationMessage message;
};

[[huxerui::composable]]
View NotificationBubble(std::shared_ptr<NotificationCenter> center, Entry entry) {
  const auto& theme = UseTheme();
  const auto tasks = UseTaskScope();
  const auto id = entry.id;
  Lifecycle([center, tasks, id, seconds = entry.message.duration] {
    if (seconds > 0.0) {
      const auto timeout = tasks.Launch([center, id, seconds]() -> Task<void> {
        co_await Delay(std::chrono::duration<double>(seconds));
        center->Dismiss(id);
      });
      return std::function<void()>([timeout] { timeout.Cancel(); });
    }
    return std::function<void()>([] {});
  }, id);

  const auto tone = entry.message.tone;
  const auto color = tone == NotificationTone::Error ? theme.colors.error :
      tone == NotificationTone::Warning ? Color::Rgb(179, 115, 19) : Color::Rgb(48, 143, 86);
  const auto symbol = tone == NotificationTone::Success ? "✓" : tone == NotificationTone::Warning ? "!" : "×";
  auto action_style = ButtonStyle::Default();
  action_style.background = Color::Transparent();
  action_style.label_style.foreground = theme.colors.primary;
  action_style.padding = EdgeInsets::Symmetric(8.0F, 5.0F);
  auto close_style = action_style;
  close_style.label_style.foreground = theme.colors.on_surface_variant;

  return Column{
      Row{
          Text(symbol).With(Foreground(color), Frame{.width = 18.0F}, Semantics{.hidden = true}),
          Text(entry.message.title, TextRole::Label).LineLimit(2).Overflow(TextOverflow::Ellipsis)
              .With(Grow(), Foreground(theme.colors.on_surface)),
          ProvideEnvironment(close_style, Button("×").OnClick([center, id] { center->Dismiss(id); })
              .With(Semantics{.label = l10n::notification_close})
              .Key("notification-close-" + std::to_string(id))),
      }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Start)),
      entry.message.text.empty() ? View{} :
          View(Text(entry.message.text).LineLimit(3).Overflow(TextOverflow::Ellipsis)
              .With(Foreground(theme.colors.on_surface_variant))),
      entry.message.details ?
          View(Row{Spacer().With(Grow()), ProvideEnvironment(action_style, Button(l10n::notification_details)
              .OnClick(entry.message.details)
              .Key("notification-details-" + std::to_string(id)))}) : View{},
  }.With(Padding(12.0F), Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch),
         Background(theme.colors.surface_container_high), Border{theme.colors.outline, 0.5F},
         CornerRadius(theme.shapes.small),
         Shadow{.color = Color::Rgb(0, 0, 0, 0.18F), .offset = {0, 2}, .blur_radius = 8.0F})
      .Key("notification-" + std::to_string(id));
}
} // namespace

struct NotificationCenter::State {
  huxerui::State<std::shared_ptr<const std::vector<Entry>>> entries{std::make_shared<const std::vector<Entry>>()};
  NotificationId next = 0;
};

NotificationCenter::NotificationCenter() : state_(std::make_shared<State>()) {}

NotificationId NotificationCenter::Show(NotificationMessage message) {
  if (!std::isfinite(message.duration) || message.duration < 0.0) {
    throw std::invalid_argument("Notification duration must be finite and nonnegative");
  }
  const auto id = ++state_->next;
  auto entries = std::make_shared<std::vector<Entry>>(*state_->entries.Get());
  if (entries->size() >= 3) entries->erase(entries->begin());
  entries->push_back({id, std::move(message)});
  state_->entries = std::move(entries);
  return id;
}

void NotificationCenter::Dismiss(NotificationId id) {
  auto entries = std::make_shared<std::vector<Entry>>(*state_->entries.Get());
  std::erase_if(*entries, [id](const auto& entry) { return entry.id == id; });
  state_->entries = std::move(entries);
}

[[huxerui::composable]]
View NotificationBubbles(std::shared_ptr<NotificationCenter> center) {
  const auto entries = center->state_->entries.Get();
  if (entries->empty()) return {};
  Views cards;
  for (const auto& entry : *entries) cards.Add(NotificationBubble(center, entry).Key(entry.id));
  // Spacers occupy layout space only: Content layer hit testing still reaches the root outside cards.
  return Column{
      Spacer().With(Grow()),
      Row{Spacer().With(Grow()), Column{std::move(cards)}
          .With(Frame{.width = 360.0F, .max_width = 360.0F}, Spacing(8.0F),
                CrossAlign(CrossAxisAlignment::Stretch))},
  }.With(Padding(12.0F), CrossAlign(CrossAxisAlignment::Stretch)).Key("notification-bubbles");
}

void InstallNotificationBubbles(WindowContext& context) {
  auto center = std::make_shared<NotificationCenter>();
  context.Provide(center);
  context.Layers().Attach({.level = LayerLevel::Notification, .pointer_policy = LayerPointerPolicy::Content,
      .trap_focus = false, .cancel_policy = LayerCancelPolicy::PassThrough},
      [center] { return NotificationBubbles(center); });
}

} // namespace folio
