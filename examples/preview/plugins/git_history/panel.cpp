#include "git_history.h"
#include "repository_source.h"

#include <freeide_side_panel.h>
#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Use the FreeIDE plugin SDK for the same platform and build configuration");

namespace {
using namespace huxerui;
using namespace git_history;

struct Labels {
  bool chinese;
  const char* operator()(const char* english, const char* zh) const { return chinese ? zh : english; }
};

struct PanelState {
  std::shared_ptr<const FileReference> repository;
  std::shared_ptr<const History> history;
  std::string error;
  bool loading = false;
  bool operator==(const PanelState&) const = default;
};

std::string CommitDate(const git_history::Row& row) {
  using namespace std::chrono;
  constexpr auto earliest = sys_days{year{1}/January/1};
  constexpr auto latest = sys_days{year{9999}/December/31};
  const auto timestamp = sys_seconds{seconds{row.author_time}};
  if (timestamp < earliest || timestamp >= latest) return "—";
  const auto local = timestamp + minutes{std::clamp(row.author_offset_minutes, -1439, 1439)};
  const auto day = floor<days>(local);
  const year_month_day date(day);
  const hh_mm_ss clock(local - day);
  auto pad = [](unsigned number) { return (number < 10 ? "0" : "") + std::to_string(number); };
  return std::to_string(int(date.year())) + "-" + pad(unsigned(date.month())) + "-" + pad(unsigned(date.day())) +
      " " + pad(static_cast<unsigned>(clock.hours().count())) + ":" + pad(static_cast<unsigned>(clock.minutes().count()));
}

View GraphCell(const git_history::Row& row, std::size_t lanes, ThemeBrightness brightness, float extent) {
  const float width = std::clamp(12.0F + 11.0F * static_cast<float>(lanes), 23.0F, 78.0F);
  const bool dark = brightness == ThemeBrightness::Dark;
  return Canvas([edges = row.edges, lane = row.lane, color = row.color, lanes, dark](PaintContext& paint, Size size) {
    constexpr std::array light{0x286B9Bu, 0x734DA3u, 0x268065u, 0xA55B29u, 0xA23D66u, 0x596E29u};
    constexpr std::array night{0x6EC1F0u, 0xBC9AF5u, 0x6FD3A9u, 0xF4AF74u, 0xF091B5u, 0xB7D471u};
    const auto ink = [&](std::size_t index) {
      const auto& palette = dark ? night : light;
      return Color::Rgba32((palette[index % palette.size()] << 8u) | 0xffu);
    };
    const auto x = [&](std::size_t index) {
      return 7.0F + static_cast<float>(index) * (size.width - 14.0F) /
          static_cast<float>(std::max<std::size_t>(lanes > 0 ? lanes - 1 : 0, 1));
    };
    const auto center = size.height * 0.5F;
    for (const auto& edge : edges) {
      const float top = edge.kind == EdgeKind::Parent ? center : 0.0F;
      const float bottom = edge.kind == EdgeKind::Incoming ? center : size.height;
      const Point start{x(edge.from_lane), top}, end{x(edge.to_lane), bottom};
      const float mid = (top + bottom) * 0.5F;
      Path path;
      path.MoveTo(start).CubicTo({start.x, mid}, {end.x, mid}, end);
      paint.StrokePath(std::move(path), ink(edge.color), StrokeStyle{.width = 1.7F});
    }
    paint.DrawCircle({x(lane), center}, 3.5F, ink(color));
  }).With(Frame{.width = width, .height = extent}, Semantics{.hidden = true});
}

View CommitDetails(DialogContext context, git_history::Row row, Labels labels) {
  return Scope([context, row = std::move(row), labels] {
    const auto& theme = UseTheme();
    std::string refs;
    for (const auto& ref : row.refs) {
      if (!refs.empty()) refs += "  ·  ";
      refs += ref.name;
    }
    return Column{
        Text(labels("Commit details", "提交详情"), TextRole::Title),
        ScrollView(Column{
            Text(row.id).With(Foreground(theme.colors.on_surface_variant)),
            Text(row.author + "  ·  " + CommitDate(row)),
            refs.empty() ? View{} : View(Text(std::move(refs)).With(Foreground(theme.colors.primary))),
            Divider(),
            Text(row.message.empty() ? row.summary : row.message),
        }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Stretch))).With(Grow(), ScrollBar()),
        Button(labels("Close", "关闭")).OnClick([context] { context.Dismiss(); }),
    }.With(Frame{.width = 430.0F, .height = 360.0F}, Padding(16.0F), Spacing(8.0F),
        Background(theme.colors.surface), CornerRadius(theme.shapes.large), CrossAlign(CrossAxisAlignment::Stretch));
  });
}

View CommitRow(const git_history::Row& row, std::size_t lanes, const ThemeSpec& theme,
               DialogHandle dialogs, Labels labels, float extent) {
  const auto summary = row.summary.empty() ? labels("(No subject)", "（无提交说明）") : row.summary;
  const auto subtitle = row.author + "  ·  " + CommitDate(row);
  auto text = Column{
      Text(summary).LineLimit(1).Overflow(TextOverflow::Ellipsis),
      Text(subtitle, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis)
          .With(Foreground(theme.colors.on_surface_variant)),
  }.With(Grow(), Spacing(2.0F), Padding(EdgeInsets{.right = 9.0F}), CrossAlign(CrossAxisAlignment::Stretch));
  return huxerui::Row{GraphCell(row, lanes, theme.brightness, extent), std::move(text)}
      .With(Frame{.height = extent}, Spacing(4.0F), CrossAlign(CrossAxisAlignment::Center),
          Focusable{}, theme.interactions.indication, PointerCursor(PointerCursorKind::Hand),
          Semantics{.role = SemanticRole::Button, .label = summary + "\n" + subtitle,
                    .descendants = SemanticDescendantPolicy::Exclude})
      .OnClick([dialogs, row, labels] { dialogs.Show(CommitDetails, row, labels); }).Key(row.id);
}

Task<void> LoadHistory(State<PanelState> state, std::shared_ptr<FilePicker> picker,
                       ApplicationHandle application, bool choose) {
  try {
    auto selected = state->repository;
    if (choose) {
      auto picked = co_await picker->OpenDirectoryAsync();
      selected = picked ? std::make_shared<const FileReference>(std::move(*picked)) : nullptr;
    }
    if (selected) {
      auto source = co_await PrepareRepository(*selected, application.Directories().temporary_directory);
      auto history = co_await RunWorker([](RepositorySource repository) {
        const auto path = repository.directory.Path();
        const auto utf8 = std::u8string_view(reinterpret_cast<const char8_t*>(path.data()), path.size());
        return std::make_shared<const History>(load(std::filesystem::path(utf8)));
      }, source);
      state = PanelState{.repository = std::move(selected), .history = std::move(history)};
      co_return;
    }
  } catch (const std::exception& error) {
    state.Update([&](PanelState& next) { next.error = error.what(); });
  }
  state.Update([](PanelState& next) { next.loading = false; });
}

View HistoryPanel() {
  return Scope([] {
    const auto& theme = UseTheme();
    const Labels labels{UseEnvironment<Locale>().LanguageTag().starts_with("zh")};
    const auto application = UseApplication();
    const auto picker = UseService<FilePicker>();
    const auto tasks = UseTaskScope();
    const auto dialogs = UseDialog();
    const auto state = UseState(PanelState{});
    const auto value = state.Get();
    const auto load_history = [state, picker, application, tasks](bool choose) {
      if (state->loading) return;
      state.Update([](PanelState& next) { next.loading = true; next.error.clear(); });
      tasks.Launch(LoadHistory(state, picker, application, choose));
    };
    auto toolbar = Flow{
        Button(labels("Open repository…", "打开仓库…")).OnClick([load_history] { load_history(true); })
            .With(Enabled(!value.loading && picker->CanOpenDirectories())),
        value.repository ? View(Button(labels("Refresh", "刷新")).OnClick([load_history] { load_history(false); })
            .With(Enabled(!value.loading))) : View{},
    }.With(Spacing(6.0F));
    View title;
    if (value.repository) {
      const auto info = value.history && !value.history->head_branch.empty()
          ? value.repository->Name() + "  ·  " + value.history->head_branch : value.repository->Name();
      title = Text(info, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Tooltip(info));
    }
    View body;
    if (value.history && !value.history->rows.empty()) {
      const auto history = value.history;
      const float extent = std::max(42.0F, 2.25F * theme.typography.body_medium + 8.0F);
      body = VirtualList(history->rows.size(), [history, theme, dialogs, labels, extent](std::size_t index) {
        return CommitRow(history->rows[index], history->lane_count, theme, dialogs, labels, extent);
      }).ItemExtent(extent).With(Grow(), ScrollBar());
    } else if (!value.loading && value.error.empty()) {
      const auto message = !value.history ? labels("Choose a Git repository to view its history.", "选择 Git 仓库以查看提交历史。")
          : value.history->error.empty() ? labels("This repository has no commits.", "此仓库还没有提交。")
                                        : value.history->error;
      body = Text(StringVariant(message)).With(Padding(10.0F), Foreground(theme.colors.on_surface_variant));
    }
    return Column{
        Column{std::move(toolbar), std::move(title)}.With(Padding(8.0F), Spacing(5.0F),
            CrossAlign(CrossAxisAlignment::Stretch)),
        Divider(),
        value.loading ? View(ProgressBar()) : View{},
        value.error.empty() ? View{} : View(Text(value.error).With(Padding(8.0F), Foreground(theme.colors.error))),
        std::move(body),
        value.history && value.history->truncated
            ? View(Text(labels("Showing up to 200 commits", "最多显示 200 条提交"), TextRole::Label)
                  .With(Padding(8.0F), Foreground(theme.colors.on_surface_variant))) : View{},
        value.history && value.history->graph_truncated
            ? View(Text(labels("Some branch lines are hidden", "部分分支连线已省略"), TextRole::Label)
                  .With(Padding(8.0F), Foreground(theme.colors.on_surface_variant))) : View{},
    }.With(CrossAlign(CrossAxisAlignment::Stretch), ClipChildren());
  });
}

class GitHistoryPanel final : public freeide::plugins::SidePanel {
public:
  View Content() override { return HistoryPanel(); }
};

constexpr auto factory = huxerui::pluginkit::BindExtension<freeide::plugins::SidePanel, GitHistoryPanel>(
    freeide::plugins::SidePanels);
} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr, factory)
