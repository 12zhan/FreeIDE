#include "tab_drag_preview_windows.h"

#if defined(_WIN32)
#include <algorithm>
#include <memory>
#include <thread>

#include <huxerui/windows/platform_registry.h>

namespace folio {
namespace {

constexpr wchar_t kClassName[] = L"FreeIDE.TabDragPreview";
constexpr DWORD kFollowIntervalMs = 4;
constexpr int kCardWidth = 176;
constexpr int kCardHeight = 34;
constexpr int kCursorOffset = 16;

COLORREF NativeColor(huxerui::Color color) {
  const auto channel = [](float value) { return static_cast<BYTE>(std::clamp(value, 0.0F, 1.0F) * 255.0F + 0.5F); };
  return RGB(channel(color.red), channel(color.green), channel(color.blue));
}

std::wstring Wide(const std::u8string& text) {
  if (text.empty()) return {};
  const auto length = static_cast<int>(text.size());
  const auto* input = reinterpret_cast<const char*>(text.data());
  const int count = MultiByteToWideChar(CP_UTF8, 0, input, length, nullptr, 0);
  if (count <= 0) return {};
  std::wstring result(count, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, input, length, result.data(), count);
  return result;
}

void FillColor(HDC dc, const RECT& rect, COLORREF color) {
  SetDCBrushColor(dc, color);
  FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

class TabDragCard {
 public:
  explicit TabDragCard(const WindowsTabDragPreview& preview)
      : name_(Wide(preview.name)), parent_(Wide(preview.parent)), code_(preview.code), dirty_(preview.dirty),
        background_(NativeColor(preview.background)), border_(NativeColor(preview.border)),
        foreground_(NativeColor(preview.foreground)), secondary_(NativeColor(preview.secondary)),
        accent_(NativeColor(preview.accent)) {}
  ~TabDragCard() { if (window_) DestroyWindow(window_); }

  void Run(std::stop_token stop, UINT dpi) {
    dpi_ = dpi;
    const auto instance = GetModuleHandleW(nullptr);
    const WNDCLASSEXW klass{
        sizeof(WNDCLASSEXW), 0, WindowProc, 0, 0, instance, nullptr, nullptr, nullptr, nullptr, kClassName, nullptr};
    if (!RegisterClassExW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    // Keep the preview unowned so Windows does not link its input queue to the OLE source window.
    const auto card = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                     kClassName, L"", WS_POPUP, 0, 0, Px(kCardWidth), Px(kCardHeight),
                                     nullptr, nullptr, instance, this);
    if (!card) return;
    if (!FollowCursor()) return;
    SetWindowPos(card, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);

    // A high-resolution timer keeps polling responsive even while OLE is busy on the UI thread.
    constexpr DWORD high_resolution = 0x00000002; // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
    auto timer = CreateWaitableTimerExW(nullptr, nullptr, high_resolution, TIMER_ALL_ACCESS);
    LARGE_INTEGER due{};
    due.QuadPart = -static_cast<LONGLONG>(kFollowIntervalMs) * 10000;
    if (timer && !SetWaitableTimer(timer, &due, kFollowIntervalMs, nullptr, nullptr, FALSE)) {
      CloseHandle(timer);
      timer = nullptr;
    }
    while (!stop.stop_requested()) {
      const DWORD count = timer ? 1 : 0;
      const auto result = MsgWaitForMultipleObjectsEx(count, timer ? &timer : nullptr, 16, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
      if (result == WAIT_FAILED) break;
      MSG message{};
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&message);
      }
      if (stop.stop_requested() || !window_) break;
      FollowCursor();
    }
    if (timer) CloseHandle(timer);
  }

 private:
  int Px(int logical) const { return MulDiv(logical, static_cast<int>(dpi_), 96); }

  bool FollowCursor() {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) return false;
    if (position_known_ && cursor.x == last_cursor_.x && cursor.y == last_cursor_.y && dpi_ == drawn_dpi_) return true;
    const int width = Px(kCardWidth);
    const int height = Px(kCardHeight);
    const int offset = Px(kCursorOffset);
    POINT location{cursor.x + offset, cursor.y + offset};
    const auto monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    if (monitor != monitor_) {
      MONITORINFO info{sizeof(MONITORINFO), {}, {}, 0};
      if (GetMonitorInfoW(monitor, &info)) {
        work_area_ = info.rcWork;
        monitor_ = monitor;
      }
    }
    if (monitor_) {
      if (location.x + width > work_area_.right) location.x = cursor.x - width - offset;
      if (location.y + height > work_area_.bottom) location.y = cursor.y - height - offset;
    }
    // Preserve the surface between frames. Only a DPI change requires rebuilding the pixels.
    if (dpi_ != drawn_dpi_) {
      const auto dpi = dpi_;
      if (!DrawLayer(location, width, height)) return false;
      drawn_dpi_ = dpi;
    } else if (!SetWindowPos(window_, nullptr, location.x, location.y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING)) {
      return false;
    }
    last_cursor_ = cursor;
    position_known_ = true;
    return true;
  }

  bool DrawLayer(POINT location, int width, int height) const {
    const auto dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) {
      DeleteDC(dc);
      return false;
    }
    const auto previous = SelectObject(dc, bitmap);
    Paint(dc, width, height);
    SIZE size{width, height};
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 235, 0};
    const bool rendered = UpdateLayeredWindow(window_, nullptr, &location, &size, dc, &origin, 0, &blend, ULW_ALPHA);
    SelectObject(dc, previous);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return rendered;
  }

  void Paint(HDC dc, int width, int height) const {
    const int saved = SaveDC(dc);
    const int line = std::max(1, Px(1));
    FillColor(dc, {0, 0, width, height}, border_);
    FillColor(dc, {line, line, width - line, height - line}, background_);
    FillColor(dc, {0, 0, width, Px(2)}, accent_);

    SetDCPenColor(dc, code_ ? accent_ : foreground_);
    const auto old_pen = SelectObject(dc, GetStockObject(DC_PEN));
    const auto old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    if (code_) {
      const POINT left[]{{Px(12), Px(13)}, {Px(8), Px(17)}, {Px(12), Px(21)}};
      const POINT right[]{{Px(17), Px(13)}, {Px(21), Px(17)}, {Px(17), Px(21)}};
      Polyline(dc, left, 3);
      Polyline(dc, right, 3);
    } else {
      Rectangle(dc, Px(9), Px(11), Px(20), Px(24));
      MoveToEx(dc, Px(12), Px(15), nullptr);
      LineTo(dc, Px(17), Px(15));
      MoveToEx(dc, Px(12), Px(19), nullptr);
      LineTo(dc, Px(17), Px(19));
    }
    if (dirty_) {
      SetDCBrushColor(dc, accent_);
      SelectObject(dc, GetStockObject(DC_BRUSH));
      SelectObject(dc, GetStockObject(NULL_PEN));
      Ellipse(dc, width - Px(17), Px(14), width - Px(10), Px(21));
    } else {
      SetDCPenColor(dc, secondary_);
      MoveToEx(dc, width - Px(17), Px(14), nullptr);
      LineTo(dc, width - Px(10), Px(21));
      MoveToEx(dc, width - Px(10), Px(14), nullptr);
      LineTo(dc, width - Px(17), Px(21));
    }
    SelectObject(dc, old_pen);
    SelectObject(dc, old_brush);

    const auto font = CreateFontW(-Px(12), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                  DEFAULT_PITCH, L"Segoe UI");
    const auto old_font = SelectObject(dc, font ? static_cast<HGDIOBJ>(font) : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    constexpr UINT text_flags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
    const int text_right = width - Px(dirty_ ? 23 : 9);
    const int parent_left = parent_.empty() ? text_right : text_right - Px(48);
    RECT name_rect{Px(26), Px(2), parent_left - Px(4), height};
    SetTextColor(dc, foreground_);
    DrawTextW(dc, name_.data(), static_cast<int>(name_.size()), &name_rect, text_flags);
    if (!parent_.empty()) {
      RECT parent_rect{parent_left, Px(2), text_right, height};
      SetTextColor(dc, secondary_);
      DrawTextW(dc, parent_.data(), static_cast<int>(parent_.size()), &parent_rect, text_flags);
    }
    SelectObject(dc, old_font);
    if (font) DeleteObject(font);
    if (saved) RestoreDC(dc, saved);
  }

  static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM key, LPARAM data) {
    if (message == WM_NCCREATE) {
      const auto* create = reinterpret_cast<const CREATESTRUCTW*>(data);
      auto* card = static_cast<TabDragCard*>(create->lpCreateParams);
      card->window_ = window;
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(card));
    }
    auto* card = reinterpret_cast<TabDragCard*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (card) {
      switch (message) {
        case WM_NCHITTEST:
          return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
          return MA_NOACTIVATE;
        case WM_DPICHANGED:
          card->dpi_ = LOWORD(key);
          return 0;
        case WM_NCDESTROY:
          SetWindowLongPtrW(window, GWLP_USERDATA, 0);
          card->window_ = nullptr;
          break;
      }
    }
    return DefWindowProcW(window, message, key, data);
  }

  HWND window_ = nullptr;
  UINT dpi_ = 96;
  UINT drawn_dpi_ = 0;
  HMONITOR monitor_ = nullptr;
  RECT work_area_{};
  POINT last_cursor_{};
  bool position_known_ = false;
  std::wstring name_;
  std::wstring parent_;
  bool code_;
  bool dirty_;
  COLORREF background_;
  COLORREF border_;
  COLORREF foreground_;
  COLORREF secondary_;
  COLORREF accent_;
};

} // namespace

std::function<void()> StartWindowsTabDragPreview(huxerui::WindowHandle window, WindowsTabDragPreview preview) {
  const auto owner = huxerui::windows::GetPlatformWindow(window);
  if (!owner) return {};
  using GetDpi = UINT (WINAPI*)(HWND);
  static const auto get_dpi = reinterpret_cast<GetDpi>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  const auto dpi = get_dpi ? get_dpi(owner) : 0U;
  try {
    auto thread = std::make_shared<std::jthread>(
        [preview = std::move(preview), dpi](std::stop_token stop) {
          try {
            TabDragCard(preview).Run(stop, dpi ? dpi : 96);
          } catch (...) {
            // The optional preview can fail without ending the drag.
          }
        });
    return [thread] { thread->request_stop(); };
  } catch (const std::system_error&) {
    return {};
  }
}

} // namespace folio
#endif
