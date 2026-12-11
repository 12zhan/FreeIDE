#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include <huxerui/view.h>

namespace huxerui { class WindowContext; }

namespace folio {

enum class NotificationTone { Success, Warning, Error };
using NotificationId = std::uint64_t;

struct NotificationMessage {
  std::string title;
  std::string text;
  NotificationTone tone = NotificationTone::Success;
  std::function<void()> details;
  // Seconds; zero keeps the notification visible until explicitly dismissed.
  double duration = 6.0;
};

// Construct and call on the owning application's UI thread. Install one per window.
class NotificationCenter {
public:
  NotificationCenter();
  NotificationId Show(NotificationMessage message);
  void Dismiss(NotificationId id);

private:
  struct State;
  std::shared_ptr<State> state_;
  friend huxerui::View NotificationBubbles(std::shared_ptr<NotificationCenter> center);
};

[[huxerui::composable]]
huxerui::View NotificationBubbles(std::shared_ptr<NotificationCenter> center);
void InstallNotificationBubbles(huxerui::WindowContext& context);

} // namespace folio
