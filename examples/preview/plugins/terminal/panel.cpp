#include <freeide_project.h>
#include <freeide_side_panel.h>
#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>
#include <huxerui/terminal.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Use the FreeIDE plugin SDK for the same platform and build configuration");

namespace {

using namespace huxerui;
using namespace huxerui::terminal;
using freeide::plugins::ProjectContext;
using TabId = std::uint64_t;

struct Labels {
  enum class Lang { En, Zh, Ja, Ko, De, Fr, Es };
  Lang lang = Lang::En;

  static Labels FromTag(std::string_view tag) {
    if (tag.starts_with("zh")) return {Lang::Zh};
    if (tag.starts_with("ja")) return {Lang::Ja};
    if (tag.starts_with("ko")) return {Lang::Ko};
    if (tag.starts_with("de")) return {Lang::De};
    if (tag.starts_with("fr")) return {Lang::Fr};
    if (tag.starts_with("es")) return {Lang::Es};
    return {Lang::En};
  }

  const char* operator()(const char* en, const char* zh, const char* ja = nullptr,
                         const char* ko = nullptr, const char* de = nullptr,
                         const char* fr = nullptr, const char* es = nullptr) const {
    switch (lang) {
    case Lang::Zh: return zh ? zh : en;
    case Lang::Ja: return ja ? ja : en;
    case Lang::Ko: return ko ? ko : en;
    case Lang::De: return de ? de : en;
    case Lang::Fr: return fr ? fr : en;
    case Lang::Es: return es ? es : en;
    case Lang::En: return en;
    }
    return en;
  }
};

struct TerminalTab {
  TabId id = 0;
  std::string title;
  std::optional<TerminalSession> session;
  std::string error;
  bool loading = false;
};

struct TerminalTabsState {
  std::vector<TerminalTab> tabs;
  std::optional<TabId> active;
  TabId next_id = 1;
};

std::optional<std::filesystem::path> ResolveWorkingDirectory(const ProjectContext& project) {
  std::error_code ec;
  if (project.local_directory) {
    const std::string raw = project.local_directory->Path();
    const std::u8string_view utf8(reinterpret_cast<const char8_t*>(raw.data()), raw.size());
    std::filesystem::path dir(utf8);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#ifdef _WIN32
  if (const char* home = std::getenv("USERPROFILE"); home && *home) {
    std::filesystem::path dir(home);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#else
  if (const char* home = std::getenv("HOME"); home && *home) {
    std::filesystem::path dir(home);
    if (std::filesystem::is_directory(dir, ec)) return dir;
  }
#endif
  return std::nullopt;
}

std::optional<TerminalShellOptions> DefaultShellOptions(std::optional<std::filesystem::path> cwd) {
#ifdef _WIN32
  return TerminalShellOptions{
      .executable = "powershell.exe",
      .arguments = {"-NoLogo", "-NoProfile"},
      .working_directory = std::move(cwd),
  };
#elif defined(__linux__) && !defined(__ANDROID__)
  const char* shell = std::getenv("SHELL");
  return TerminalShellOptions{
      .executable = (shell && *shell) ? shell : "/bin/bash",
      .arguments = {},
      .working_directory = std::move(cwd),
      .environment = {},
  };
#elif defined(__APPLE__) && TARGET_OS_OSX
  const char* shell = std::getenv("SHELL");
  return TerminalShellOptions{
      .executable = (shell && *shell) ? shell : "/bin/zsh",
      .arguments = {},
      .working_directory = std::move(cwd),
      .environment = {},
  };
#else
  (void)cwd;
  return std::nullopt;
#endif
}

TerminalResult<TerminalSession> OpenFallbackCommands(const std::optional<std::filesystem::path>& cwd) {
  return CreateCommandSession({
      .prompt = "freeide \xE2\x9D\xAF ",
      .commands = {
          {.name = "pwd", .help = "Print working directory",
           .handler = [cwd](TerminalCommandContext context) -> Task<int> {
             const std::string line = cwd ? cwd->string() + '\n' : std::string("(no local directory)\n");
             co_return (co_await context.output.WriteAsync(line)).Succeeded() ? 0 : 1;
           }},
          {.name = "ls", .help = "List files in the current directory",
           .handler = [cwd](TerminalCommandContext context) -> Task<int> {
             if (!cwd) {
               co_return (co_await context.output.WriteAsync("(no local directory)\n")).Succeeded() ? 0 : 1;
             }
             std::error_code ec;
             std::string listing;
             for (const auto& entry : std::filesystem::directory_iterator(*cwd, ec)) {
               if (context.stop_token.stop_requested()) co_return 1;
               listing += entry.path().filename().string();
               if (entry.is_directory(ec)) listing += '/';
               listing += '\n';
             }
             if (ec) {
               (void)co_await context.output.WriteAsync(ec.message() + '\n');
               co_return 1;
             }
             co_return (co_await context.output.WriteAsync(std::move(listing))).Succeeded() ? 0 : 1;
           }},
          {.name = "echo", .help = "Print arguments",
           .handler = [](TerminalCommandContext context) -> Task<int> {
             std::string line;
             for (const auto& argument : context.arguments) {
               if (!line.empty()) line += ' ';
               line += argument;
             }
             co_return (co_await context.output.WriteAsync(line + '\n')).Succeeded() ? 0 : 1;
           }},
      },
  });
}

std::string StatusText(const TerminalSnapshot& snapshot, Labels labels) {
  if (snapshot.error) return snapshot.error->message;
  if (snapshot.active_command) {
    return snapshot.active_command->cancelling
        ? labels("Stopping", "正在停止", "停止中", "중지 중", "Wird gestoppt", "Arrêt", "Deteniendo")
        : std::string(labels("Running ", "运行中 ", "実行中 ", "실행 중 ", "Läuft ", "Exécution ", "Ejecutando ")) +
              snapshot.active_command->name;
  }
  switch (snapshot.status) {
  case TerminalStatus::Open: return labels("Ready", "就绪", "準備完了", "준비됨", "Bereit", "Prêt", "Listo");
  case TerminalStatus::Closing: return labels("Closing", "正在关闭", "終了中", "닫는 중", "Wird geschlossen", "Fermeture", "Cerrando");
  case TerminalStatus::Closed: return labels("Closed", "已关闭", "終了", "닫힘", "Geschlossen", "Fermé", "Cerrado");
  case TerminalStatus::Failed: return labels("Failed", "失败", "失敗", "실패", "Fehlgeschlagen", "Échec", "Error");
  case TerminalStatus::Exited:
    if (snapshot.exit && snapshot.exit->code) {
      return std::string(labels("Exited (", "已退出 (", "終了 (", "종료 (", "Beendet (", "Terminé (", "Finalizado (")) +
             std::to_string(*snapshot.exit->code) + ")";
    }
    return labels("Disconnected", "已断开", "切断", "연결 끊김", "Getrennt", "Déconnecté", "Desconectado");
  }
  return {};
}

void CloseSession(TerminalSession session, const TaskScope& app_tasks) {
  app_tasks.Launch([session = std::move(session)]() -> Task<void> {
    (void)co_await session.CloseAsync();
  });
}

void StartTabSession(TabId tab_id, State<TerminalTabsState> tabs, const TaskScope& tasks,
                     const TaskScope& app_tasks, const ViewHandle& focus,
                     std::optional<std::filesystem::path> cwd) {
  tasks.Launch([tab_id, tabs, app_tasks, focus, cwd = std::move(cwd)]() -> Task<void> {
    auto shell = DefaultShellOptions(cwd);
    auto result = shell
        ? co_await OpenShellAsync(std::move(*shell))
        : OpenFallbackCommands(cwd);
    bool should_focus = false;
    std::optional<TerminalSession> orphan;
    tabs.Update([&](TerminalTabsState& state) {
      const auto it = std::ranges::find(state.tabs, tab_id, &TerminalTab::id);
      if (it == state.tabs.end()) {
        if (result.Succeeded()) orphan = std::move(result).Value();
        return;
      }
      it->loading = false;
      if (result.Succeeded()) {
        if (it->session) orphan = std::move(*it->session);
        it->session = std::move(result).Value();
        it->error.clear();
        should_focus = state.active == tab_id;
      } else {
        it->error = std::move(result).Error().message;
      }
    });
    if (orphan) CloseSession(std::move(*orphan), app_tasks);
    if (should_focus) focus.RequestFocus();
  });
}

View ActiveTerminalView(ProjectContext project) {
  const auto& theme = UseTheme();
  const Labels labels = Labels::FromTag(UseEnvironment<Locale>().LanguageTag());
  const auto tasks = UseTaskScope();
  const auto app_tasks = UseApplicationTaskScope();
  const auto host = UseEnvironment<freeide::plugins::SidePanelHost>();
  const auto focus = UseViewHandle();
  const auto tabs = UseState(TerminalTabsState{});
  const auto cwd = ResolveWorkingDirectory(project);

  const auto add_tab = [tabs, tasks, app_tasks, focus, cwd, labels] {
    TabId id = 0;
    tabs.Update([&](TerminalTabsState& state) {
      id = state.next_id++;
      state.tabs.push_back(TerminalTab{
          .id = id,
          .title = std::string(labels("Terminal ", "终端 ", "ターミナル ", "터미널 ", "Terminal ", "Terminal ", "Terminal ")) +
                   std::to_string(id),
          .session = std::nullopt,
          .error = {},
          .loading = true,
      });
      state.active = id;
    });
    StartTabSession(id, tabs, tasks, app_tasks, focus, cwd);
  };

  const auto revive_tab = [tabs, tasks, app_tasks, focus, cwd](TabId id) {
    std::optional<TerminalSession> previous;
    tabs.Update([&](TerminalTabsState& state) {
      const auto it = std::ranges::find(state.tabs, id, &TerminalTab::id);
      if (it == state.tabs.end()) return;
      previous = std::move(it->session);
      it->session.reset();
      it->error.clear();
      it->loading = true;
    });
    if (previous) CloseSession(std::move(*previous), app_tasks);
    StartTabSession(id, tabs, tasks, app_tasks, focus, cwd);
  };

  const auto close_tab = [tabs, app_tasks, host](TabId id) {
    std::optional<TerminalSession> removed;
    bool closed_last = false;
    tabs.Update([&](TerminalTabsState& state) {
      const auto it = std::ranges::find(state.tabs, id, &TerminalTab::id);
      if (it == state.tabs.end()) return;
      removed = std::move(it->session);
      const auto next_it = state.tabs.erase(it);
      if (state.tabs.empty()) {
        state.active.reset();
        closed_last = true;
      } else if (state.active == id) {
        state.active = next_it == state.tabs.end() ? state.tabs.back().id : next_it->id;
      }
    });
    if (removed) CloseSession(std::move(*removed), app_tasks);
    if (closed_last && host.close && *host.close) (*host.close)();
  };

  Lifecycle([add_tab, tabs, app_tasks] {
    if (tabs->tabs.empty()) add_tab();
    return [tabs, app_tasks] {
      for (const auto& tab : tabs->tabs) {
        if (tab.session) CloseSession(*tab.session, app_tasks);
      }
    };
  }, project.id);

  const auto state = tabs.Get();
  Views tab_views;
  for (const auto& tab : state.tabs) {
    const bool selected = state.active == tab.id;
    auto select_button = Text(tab.title, TextRole::Label)
        .With(Padding(EdgeInsets::Symmetric(8.0F, 4.0F)),
              PointerCursor(PointerCursorKind::Hand),
              Focusable{},
              Semantics{.role = SemanticRole::Tab, .label = tab.title, .selected = selected})
        .OnClick([tabs, focus, id = tab.id] {
          tabs.Update([id](TerminalTabsState& next) { next.active = id; });
          focus.RequestFocus();
        });
    auto close_button = Text("\xC3\x97", TextRole::Label)
        .With(Padding(EdgeInsets::Symmetric(6.0F, 4.0F)),
              Foreground(theme.colors.on_surface_variant),
              PointerCursor(PointerCursorKind::Hand),
              Tooltip(labels("Close tab", "关闭标签页", "タブを閉じる", "탭 닫기", "Tab schließen", "Fermer l'onglet", "Cerrar pestaña")),
              Focusable{},
              Semantics{.role = SemanticRole::Button,
                        .label = labels("Close tab", "关闭标签页", "タブを閉じる", "탭 닫기", "Tab schließen", "Fermer l'onglet", "Cerrar pestaña")})
        .OnClick([close_tab, id = tab.id] { close_tab(id); });
    tab_views.Add(Row{std::move(select_button), std::move(close_button)}
        .With(CrossAlign(CrossAxisAlignment::Center),
              CornerRadius(theme.shapes.small),
              Background(selected ? theme.colors.surface_container_highest : theme.colors.surface_container_low))
        .Key(tab.id));
  }
  tab_views.Add(Text("+", TextRole::Label)
      .With(Padding(EdgeInsets::Symmetric(10.0F, 4.0F)),
            CornerRadius(theme.shapes.small),
            Background(theme.colors.surface_container_low),
            PointerCursor(PointerCursorKind::Hand),
            Tooltip(labels("New terminal", "新建终端", "新しいターミナル", "새 터미널", "Neues Terminal", "Nouveau terminal", "Nueva terminal")),
            Focusable{},
            Semantics{.role = SemanticRole::Button,
                      .label = labels("New terminal", "新建终端", "新しいターミナル", "새 터미널", "Neues Terminal", "Nouveau terminal", "Nueva terminal")})
      .OnClick(add_tab));

  auto tab_bar = ScrollView(Row{std::move(tab_views)}.With(Padding(EdgeInsets::Symmetric(6.0F, 4.0F)), Spacing(4.0F)))
      .ScrollAxis(Axis::Horizontal)
      .With(Frame{.height = 34.0F}, Background(theme.colors.surface_container), ScrollBar());

  const auto active_it = state.active
      ? std::ranges::find(state.tabs, *state.active, &TerminalTab::id)
      : state.tabs.end();

  View body;
  View status_bar;
  if (active_it != state.tabs.end()) {
    const auto& tab = *active_it;
    if (tab.session) {
      const auto snapshot = tab.session->Snapshot();
      const bool ended = snapshot.status == TerminalStatus::Exited ||
                         snapshot.status == TerminalStatus::Failed ||
                         snapshot.status == TerminalStatus::Closed;
      const auto size_label = std::to_string(snapshot.size.columns) + " \xC3\x97 " + std::to_string(snapshot.size.rows);
      TerminalStyle terminal_style{
          .font = Font::Monospace(13.0F),
          .line_height_scale = 1.2F,
          .foreground = theme.colors.on_surface,
          .background = theme.colors.surface,
          .cursor = theme.colors.primary,
          .selection = theme.colors.primary_container,
          .ansi = std::nullopt,
      };
      body = Terminal(*tab.session, std::move(terminal_style))
          .Key(tab.id)
          .With(Grow(), focus, Semantics{.identifier = "freeide-terminal"});
      status_bar = Row{
          Text(StatusText(snapshot, labels))
              .Style({Font::System(12.0F), snapshot.error ? theme.colors.error : theme.colors.on_surface_variant})
              .LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow()),
          ended ? View(Button(labels("Revive", "唤醒", "再起動", "다시 시작", "Neu starten", "Relancer", "Reactivar"))
                         .OnClick([revive_tab, id = tab.id] { revive_tab(id); })) : View{},
          Text(size_label).Style({Font::Monospace(12.0F), theme.colors.on_surface_variant}),
      }.With(Padding(EdgeInsets::Symmetric(8.0F, 4.0F)), Spacing(8.0F),
             CrossAlign(CrossAxisAlignment::Center), Background(theme.colors.surface_container));
    } else if (tab.loading) {
      body = Column{ProgressBar()}.With(Grow(), Padding(12.0F));
    } else if (!tab.error.empty()) {
      body = Column{
          Text(tab.error).With(Foreground(theme.colors.error)),
          Button(labels("Retry", "重试", "再試行", "재시도", "Wiederholen", "Réessayer", "Reintentar"))
              .OnClick([revive_tab, id = tab.id] { revive_tab(id); }),
      }.With(Grow(), Padding(12.0F), Spacing(8.0F), CrossAlign(CrossAxisAlignment::Start));
    }
  } else {
    body = Column{
        Text(labels("No active terminal tabs.", "暂无打开的终端标签页。", "開いているターミナルタブがありません。", "열린 터미널 탭이 없습니다.", "Keine aktiven Terminal-Tabs.", "Aucun onglet de terminal actif.", "No hay pestañas de terminal activas."))
            .With(Foreground(theme.colors.on_surface_variant)),
        Button(labels("New terminal", "新建终端", "新しいターミナル", "새 터미널", "Neues Terminal", "Nouveau terminal", "Nueva terminal")).OnClick(add_tab),
    }.With(Grow(), Padding(12.0F), Spacing(8.0F), CrossAlign(CrossAxisAlignment::Start));
  }

  return Column{
      std::move(tab_bar),
      Divider(),
      std::move(body),
      std::move(status_bar),
  }.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch), ClipChildren());
}

View TerminalPanel() {
  return Scope([]() -> View {
    auto project = UseEnvironment<ProjectContext>();
    const auto key = project.id.empty() ? std::string("__default__") : project.id;
    return Scope(ActiveTerminalView, std::move(project)).Key(key);
  });
}

class TerminalSidePanel final : public freeide::plugins::SidePanel {
public:
  View Content() override { return TerminalPanel(); }
};

constexpr auto factory = huxerui::pluginkit::BindExtension<freeide::plugins::SidePanel, TerminalSidePanel>(
    freeide::plugins::SidePanels);

} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr, factory)
