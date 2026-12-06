#include "plugin_install_ui.h"

#include "appearance.h"
#include "app_resources.h"
#include "labels.h"

#include <algorithm>
#include <map>

using namespace huxerui;

namespace folio {
namespace l10n = app::strings;
namespace {

View PluginIdentity(std::string value, const ThemeSpec& theme) {
  const auto label = value;
  return EllipsizedLabel(std::move(value), theme.colors.on_surface).With(Tooltip(label));
}

View PackageField(StringVariant label, View value, const ThemeSpec& theme) {
  return Column{Text(std::move(label), TextRole::Label).With(Foreground(theme.colors.on_surface_variant)),
                std::move(value)}
      .With(Spacing(3.0F), CrossAlign(CrossAxisAlignment::Stretch));
}

View PackageSurface(View content, const ThemeSpec& theme) {
  return std::move(content).With(Padding(12.0F), Background(theme.colors.surface_container_low),
                              CornerRadius(theme.shapes.medium));
}

StringResource PhaseLabel(PluginInstallPhase phase) {
  switch (phase) {
    case PluginInstallPhase::Extracting: return l10n::plugins_extracting;
    case PluginInstallPhase::Validating: return l10n::plugins_validating;
    case PluginInstallPhase::Installing: return l10n::plugins_installing;
    case PluginInstallPhase::Installed: return l10n::plugins_installed;
    case PluginInstallPhase::Failed: return l10n::plugins_install_failed;
  }
  return l10n::plugins_installing;
}

} // namespace

[[huxerui::composable]]
View PluginInstallConfirmation(DialogContext context, PluginPackagePreview package,
                               std::function<void()> cancel, std::function<void()> install) {
  const auto& theme = UseTheme();
  const auto safe_action = UseViewHandle();
  Lifecycle([safe_action] { safe_action.RequestFocus(); });
  std::map<std::string, unsigned> extension_counts;
  for (const auto& extension : package.extensions) ++extension_counts[extension];
  Views extensions;
  for (const auto& [extension, count] : extension_counts) {
    extensions.Add(Text(count > 1 ? extension + " × " + std::to_string(count) : extension));
  }
  auto details = PackageSurface(Column{
      PackageField(l10n::plugins_package_file, PluginIdentity(package.filename, theme), theme),
      PackageField(l10n::plugins_package_id, PluginIdentity(package.id, theme), theme),
      PackageField(l10n::plugins_package_version, PluginIdentity(package.version, theme), theme),
      PackageField(l10n::plugins_package_platform, PluginIdentity(package.target, theme), theme),
      PackageField(l10n::plugins_package_extensions,
                   Column{std::move(extensions)}.With(Spacing(3.0F), CrossAlign(CrossAxisAlignment::Stretch)), theme),
  }.With(Spacing(9.0F), CrossAlign(CrossAxisAlignment::Stretch)), theme);
  return ScrollableDialogPanel(
      Text(l10n::plugins_confirm_title, TextRole::Title),
      ScrollView(Column{std::move(details),
          Text(l10n::plugins_native_notice).With(Foreground(theme.colors.on_surface_variant))}
          .With(Spacing(10.0F), Padding(EdgeInsets{.right = 5.0F}), CrossAlign(CrossAxisAlignment::Stretch)))
          .With(ScrollBar()),
      Column{Divider(), DialogActions(theme,
          Button(l10n::cancel).OnClick([context, cancel] { if (context.Dismiss()) cancel(); }).With(safe_action),
          Button(l10n::plugins_confirm_install).OnClick([context, install] { if (context.Dismiss()) install(); }))}
          .With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Stretch)),
      theme, 460.0F).Key("plugin-install-confirmation");
}

[[huxerui::composable]]
View PluginInstallCard(const PluginInstallStatus& status) {
  const auto& theme = UseTheme();
  const auto log_open = UseState(std::optional<bool>{});
  const auto clipboard = UseApplication().Clipboard();
  const auto copied = UseState(false);
  const bool failed = status.phase == PluginInstallPhase::Failed;
  const bool extracting = status.phase == PluginInstallPhase::Extracting;
  const bool working = extracting || status.phase == PluginInstallPhase::Validating ||
      status.phase == PluginInstallPhase::Installing;
  const auto phase_color = failed ? theme.colors.error : theme.colors.on_surface;
  const auto progress = std::clamp(status.progress, 0.0F, 1.0F);
  auto heading = Row{
      Text(PhaseLabel(status.phase), TextRole::Label).With(Grow(), Foreground(phase_color)),
      extracting ? View(Text(std::to_string(static_cast<int>(progress * 100.0F)) + "%", TextRole::Label)) : View{},
  }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center));
  const bool show_log = log_open.Get().value_or(failed);
  View details;
  if (!status.log.empty() && show_log) {
    std::string log;
    for (const auto& line : status.log) {
      if (!log.empty()) log += '\n';
      log += line;
    }
    details = Column{
        ScrollView(Text(log).With(Foreground(theme.colors.on_surface_variant)))
            .With(Frame{.max_height = 160.0F}, ScrollBar()).Key("plugin-install-log"),
        Flow{Button(copied.Get() ? l10n::plugins_log_copied : l10n::plugins_copy_log)
            .OnClick([clipboard, copied, log = std::move(log)] {
              copied = clipboard->WriteText(log);
            }).With(DialogActionFrame())}.With(MainAlign(MainAxisAlignment::End)),
    }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Stretch));
  }
  return PackageSurface(Column{
      std::move(heading),
      PluginIdentity(status.filename, theme),
      working ? (extracting ? View(ProgressBar(progress)) : View(ProgressBar{})) : View{},
      status.log.empty() ? View{} : View(Flow{
          Button(show_log ? l10n::plugins_hide_log : l10n::plugins_install_log)
              .OnClick([log_open, copied, show_log] {
                copied = false;
                log_open = !show_log;
              }).With(DialogActionFrame(), Semantics{.identifier = "plugin-log-toggle", .expanded = show_log}),
      }),
      std::move(details),
  }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Stretch)), theme).Key("plugin-install-status");
}

[[huxerui::composable]]
View InstalledPluginRow(std::string id, std::string version, bool enabled, View toggle, View remove) {
  const auto& theme = UseTheme();
  auto identity = Column{
      PluginIdentity(std::move(id), theme),
      Flow{Text(std::move(version), TextRole::Label),
          Text(enabled ? l10n::plugins_state_enabled : l10n::plugins_state_disabled, TextRole::Label)}
          .With(Spacing(8.0F), Foreground(theme.colors.on_surface_variant)),
  }.With(Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch));
  return PackageSurface(Column{
      std::move(identity),
      Flow{View(toggle).With(DialogActionFrame()),
          View(remove).With(DialogActionFrame(), Foreground(theme.colors.error))}
          .With(Spacing(6.0F), MainAlign(MainAxisAlignment::End)),
  }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Stretch)), theme);
}

} // namespace folio
