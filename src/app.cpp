#include <huxerui/huxerui.h>

#include <algorithm>
#include <cmath>
#include <map>

#include "app_resources.h"
#include "appearance.h"
#include "settings.h"
#include "editor_plugins.h"
#include "status_bar.h"
#include "workbench.h"

using namespace huxerui;
using folio::FindField;
using folio::FindPanelState;
using folio::UiFontScale;

namespace l10n = app::strings;

namespace {

struct FindNavigation {
  std::size_t count;
  std::optional<std::size_t> selected;
  bool ready;
  std::function<void(bool forward)> move;
};

struct FindReplacement {
  State<TextEditingValue> value;
  bool enabled;
  std::function<void(bool all)> apply;
};

void SetFindFieldFocus(State<FindPanelState> find, FindField field, bool focused) {
  find.Update([field, focused](FindPanelState& state) {
    if (focused) {
      state.focused = field;
    } else if (state.focused == field) {
      state.focused = FindField::None;
    }
  });
}

[[huxerui::composable]]
View FindBar(State<TextEditingValue> query, ViewHandle focus, State<FindPanelState> find, FindNavigation navigation,
             FindReplacement replacement, bool read_only, std::function<void()> close) {
  const auto& theme = UseTheme();
  const auto& colors = theme.colors;
  const bool compact = UseViewportClass() == ViewportClass::Compact;
  const bool touch = !UseApplication().SupportsMultipleWindows();
  const float size = touch ? 44.0F : 36.0F;
  const Frame button_size{.width = compact ? 32.0F : size, .height = size};
  const Frame toggle_size{.width = compact ? 36.0F : size, .height = size};
  auto style = UseEnvironment<TextFieldStyle>();
  style.show_label = false;
  style.text_style.font = style.text_style.font.WithSize(theme.typography.body_medium);
  style.placeholder_style.font = style.placeholder_style.font.WithSize(theme.typography.body_medium);
  style.standard = {.border = Color::Transparent(), .hovered_border = Color::Transparent(),
                    .focused_border = Color::Transparent(), .minimum_height = size};
  style.padding = EdgeInsets::Symmetric(compact ? 7.0F : 9.0F, 5.0F);
  style.leading_icon_size = 15.0F;
  style.icon_spacing = 7.0F;

  auto search = TextField(query);
  if (!compact) {
    search = std::move(search).LeadingIcon(app::images::search);
  }
  const auto field = std::move(search)
      .Label(l10n::find_in_document)
      .Placeholder(compact ? l10n::find_text : l10n::find_in_document)
      .Variant(TextFieldVariant::Standard)
      .LineLimits(TextFieldLineLimits::SingleLine())
      .InputConfiguration({.action = TextInputAction::Search, .autocorrect = false})
      .OnChanged([query](const TextEditingValue& value) { query = value; })
      .OnSubmitted([move = navigation.move] { move(true); })
      .On<ViewEvents::FocusChanged>([find](bool value) {
        SetFindFieldFocus(find, FindField::Query, value);
      })
      .On<ViewEvents::KeyIntercept>([move = navigation.move, query](const KeyEvent& event) {
        if (event.type != KeyEventType::Down || event.key != Key::Enter || !event.modifiers.shift ||
            event.modifiers.control || event.modifiers.alt || event.modifiers.meta || query->composition) {
          return false;
        }
        move(false);
        return true;
      })
      .With(focus, Grow(), Semantics{.role = SemanticRole::SearchField, .identifier = "find-query"});
  StringVariant count;
  StringVariant announcement;
  if (!query->text.empty()) {
    if (!navigation.ready) {
      count = "…";
      announcement = l10n::searching;
    } else if (navigation.selected && *navigation.selected < navigation.count) {
      count = std::to_string(*navigation.selected + 1) + (compact ? "/" : " / ") + std::to_string(navigation.count);
      announcement = StringVariant::Format(l10n::match_position, *navigation.selected + 1, navigation.count);
    } else {
      count = navigation.count == 0 && !compact
          ? StringVariant{l10n::no_matches} : StringVariant{std::to_string(navigation.count)};
      announcement = StringVariant::Format(navigation.count == 1 ? l10n::match_count_one : l10n::match_count_many,
                                           navigation.count);
    }
  }
  const bool can_navigate = navigation.count != 0 && !query->composition;
  const auto arrow = [&](const ImageResource& icon, StringVariant label, bool forward) {
    return IconButton(icon, label).OnClick([move = navigation.move, forward] { move(forward); })
        .With(button_size, Focusable(!touch), Enabled(can_navigate), Tooltip(label));
  };
  const auto group = Row {
    ProvideEnvironment(style, field),
    Text(count, TextRole::Label).Align(TextAlign::Center).VerticalAlign(TextVerticalAlign::Center)
        .LineLimit(1).Overflow(TextOverflow::Ellipsis)
        .With(Frame{.height = 18.0F, .min_width = compact ? 24.0F : 72.0F,
                    .max_width = compact ? std::optional{52.0F} : std::nullopt},
              FontSize(11.0F * UiFontScale(theme)), ClipChildren(), Foreground(colors.on_surface_variant),
              Semantics{.label = announcement, .identifier = "find-count", .live_region = SemanticLiveRegion::Polite,
                        .hidden = query->text.empty()}),
    arrow(app::images::chevron_up, l10n::previous_match, false),
    arrow(app::images::chevron_down, l10n::next_match, true),
  }.With(Grow(), CrossAlign(CrossAxisAlignment::Center), Background(colors.surface),
         Border{find->focused == FindField::Query ? colors.primary : colors.outline, 1.0F},
         CornerRadius(theme.shapes.medium));
  const auto replace_open = !read_only && find->replace_open;
  const auto toggle_label = replace_open ? l10n::hide_replacement : l10n::find_and_replace;
  View replace_controls;
  if (replace_open) {
    const auto replacement_field = Row {
      ProvideEnvironment(style, TextField(replacement.value)
          .Label(l10n::replacement_text)
          .Placeholder(l10n::replacement_text)
          .Variant(TextFieldVariant::Standard)
          .LineLimits(TextFieldLineLimits::SingleLine())
          .InputConfiguration({.autocorrect = false})
          .OnChanged([value = replacement.value](const TextEditingValue& next) { value = next; })
          .On<ViewEvents::FocusChanged>([find](bool value) { SetFindFieldFocus(find, FindField::Replacement, value); })
          .With(Grow(), Semantics{.identifier = "replace-text"})),
    }.With(Frame{.height = size}, Background(colors.surface),
           Border{find->focused == FindField::Replacement ? colors.primary : colors.outline, 1.0F},
           CornerRadius(theme.shapes.medium));
    const auto action = [&](StringResource label, bool all) {
      return Button(label).OnClick([apply = replacement.apply, all] { apply(all); })
          .With(Frame{.min_height = size}, Enabled(replacement.enabled));
    };
    const auto buttons = Row {action(l10n::replace, false), action(l10n::replace_all, true)}
        .With(Spacing(5.0F), MainAlign(compact ? MainAxisAlignment::End : MainAxisAlignment::Start),
              CrossAlign(CrossAxisAlignment::Center));
    replace_controls = compact
        ? View(Column {replacement_field, buttons}.With(Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch)))
        : View(Row {View(replacement_field).With(Grow()), buttons}
                   .With(Spacing(5.0F), CrossAlign(CrossAxisAlignment::Center)));
  }
  return Column {
    Row {
      read_only ? View{} : View(IconButton(replace_open ? app::images::chevron_down : app::images::chevron_right,
                                          toggle_label)
          .OnClick([find, focus, touch] {
            const bool restore_query = find->replace_open && find->focused == FindField::Replacement && !touch;
            find.Update([](FindPanelState& state) {
              state.replace_open = !state.replace_open;
              if (!state.replace_open && state.focused == FindField::Replacement) {
                state.focused = FindField::None;
              }
            });
            if (restore_query) {
              focus.RequestFocus();
            }
          }).With(toggle_size, Focusable(!touch), Tooltip(toggle_label),
                  Semantics{.identifier = "toggle-replace", .expanded = replace_open})),
      group,
      IconButton(app::images::close, l10n::close_find).OnClick(close).With(button_size, Tooltip(l10n::close_find)),
    }.With(Spacing(compact ? 3.0F : 5.0F), CrossAlign(CrossAxisAlignment::Center)).Key("query-row"),
    replace_controls ? std::move(replace_controls).Key("replace-controls") : View{},
  }.On<ViewEvents::KeyIntercept>([close, query, value = replacement.value](const KeyEvent& event) {
    if (event.type == KeyEventType::Down && event.key == Key::Escape && !query->composition && !value->composition) {
      close();
      return true;
    }
    return false;
  }).With(Padding(EdgeInsets::Symmetric(compact ? 8.0F : 14.0F, 6.0F)),
          Spacing(5.0F),
          CrossAlign(CrossAxisAlignment::Stretch),
          Background(colors.surface_container));
}

} // namespace

namespace folio {

namespace ce = huxerui::codeeditor;

namespace {

struct SourceHighlightResult {
  ce::DecorationResult decorations;
  std::map<std::uint32_t, ce::EditorTextStyle> styles;
};

SourceHighlightResult HighlightSource(const std::string& text, const std::string& language, Color background,
                                      const std::shared_ptr<const InstalledSyntax>& syntax) {
  SourceHighlightResult result;
  result.decorations.syntax_spans.mode = ce::ApplyMode::ReplaceAll;
  const auto& highlight_code = syntax ? syntax->highlight : DefaultSyntaxPresentation().highlight;
  const auto highlights = highlight_code(text, language, background);
  if (highlights.empty()) return result;

  std::vector<std::pair<TextOffset, TextOffset>> lines;
  TextOffset start = 0;
  TextOffset offset = 0;
  for (unsigned char byte : text) {
    if (byte == '\n') {
      lines.emplace_back(start, offset);
      start = offset + 1;
    }
    if ((byte & 0xc0) != 0x80) offset += byte >= 0xf0 ? 2 : 1;
  }
  lines.emplace_back(start, offset);
  std::size_t line = 0;
  for (const auto& highlight : highlights) {
    const auto color = highlight.foreground;
    const auto channel = [](float value) { return static_cast<std::uint32_t>(std::lround(value * 255.0F)); };
    const auto id = 0x01000000U | (channel(color.red) << 16U) | (channel(color.green) << 8U) | channel(color.blue);
    while (line < lines.size() && lines[line].second < highlight.range.start) ++line;
    for (std::size_t row = line; row < lines.size() && lines[row].first < highlight.range.end; ++row) {
      const auto first = std::max(lines[row].first, highlight.range.start);
      const auto last = std::min(lines[row].second, highlight.range.end);
      if (first >= last) continue;
      result.styles.try_emplace(id, ce::EditorTextStyle{color});
      result.decorations.syntax_spans.values[row].push_back({
          static_cast<std::uint32_t>(first - lines[row].first), static_cast<std::uint32_t>(last - first), id});
    }
  }
  return result;
}

class SourceHighlighter final : public ce::DecorationProvider {
 public:
  SourceHighlighter(ce::EditorController editor, std::string language, Color background,
                    std::shared_ptr<const InstalledSyntax> syntax)
      : editor_(std::move(editor)), language_(std::move(language)), background_(background), syntax_(std::move(syntax)) {}

  std::set<ce::DecorationType> GetCapabilities() const override { return {ce::DecorationType::SyntaxHighlight}; }

  Task<void> ProvideDecorations(ce::DecorationContext context, ce::DecorationReceiver receiver) override {
    if (!context.document_text) co_return;
    auto result = co_await RunWorker([](std::shared_ptr<const std::string> text, std::string language, Color background,
                                        std::shared_ptr<const InstalledSyntax> syntax) {
      return HighlightSource(*text, language, background, syntax);
    }, context.document_text, language_, background_, syntax_);
    if (receiver.IsCancelled()) co_return;
    if (!result.styles.empty()) editor_.RegisterBatchTextStyles(std::move(result.styles));
    receiver.Accept(std::move(result.decorations));
  }

 private:
  ce::EditorController editor_;
  std::string language_;
  Color background_;
  std::shared_ptr<const InstalledSyntax> syntax_;
};

} // namespace

[[huxerui::composable]]
View SourceEditorPane(ce::EditorController editor, SourceEditorOptions options) {
  const auto find_focus = UseViewHandle();
  const auto query = UseState(TextEditingValue{});
  const auto replacement = UseState(TextEditingValue{});
  const auto ready = UseState(false);
  const auto revision = UseState(std::uint64_t{0});
  const auto search = UseState(std::optional<ce::SearchState>{});
  const auto cursor = UseState(ce::TextPosition{});
  const auto find = options.find;
  const auto& theme = UseTheme();
  const auto settings = UseService<SettingsStore>();
  const bool showing_find = options.active && find->open;
  const auto refresh = [=] {
    if (!ready.Get() || query->composition) return;
    if (find->open && !query->text.empty()) {
      editor.Search({.pattern = query->text, .options = {.case_sensitive = true}});
    } else {
      editor.ClearSearch();
    }
    search = editor.GetSearchState();
  };
  Lifecycle([find_focus, showing_find] {
    if (showing_find) find_focus.RequestFocus();
  }, showing_find, find->focus_request);
  Lifecycle(refresh, ready.Get(), find->open, query->text, query->composition.has_value(), revision.Get());

  View find_bar;
  if (showing_find) {
    const auto& matches = search.Get();
    const bool current = matches && matches->pattern == query->text;
    const std::size_t count = current ? matches->match_count : 0;
    std::optional<std::size_t> selected;
    if (current && matches->current_index >= 0) selected = static_cast<std::size_t>(matches->current_index);
    find_bar = FindBar(query, find_focus, find, {count, selected, current, [=](bool forward) {
      if (query->composition) return;
      if (forward) editor.FindNextSearchMatch();
      else editor.FindPreviousSearchMatch();
      search = editor.GetSearchState();
    }}, {replacement, options.available && !options.read_only && count > 0 && !query->composition &&
        !replacement->composition && query->text != replacement->text, [=](bool all) {
      const auto matches = editor.GetSearchState();
      if (!matches || matches->pattern != query->text || query->composition || replacement->composition) return;
      if (all) editor.ReplaceAllSearchMatches(replacement->text);
      else if (matches->has_current_match || editor.FindNextSearchMatch()) editor.ReplaceCurrentSearchMatch(replacement->text);
      search = editor.GetSearchState();
    }}, options.read_only, [find, focus = options.focus, desktop = UseApplication().SupportsMultipleWindows()] {
      find.Update([](FindPanelState& state) {
        state.open = false;
        state.focused = FindField::None;
      });
      if (desktop) focus.RequestFocus();
    });
  }

#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  const auto editor_service = UseService<EditorPluginService>();
  const auto plugins = editor_service->plugins;
  const auto editor_focused = UseState(false);
  const auto mount = UseState(std::shared_ptr<EditorPluginMount>{});
  const auto document_load_revision = UseState(std::uint64_t{0});
  const auto plugin_key_revision = UseState(std::uint64_t{0});
  const bool plugin_available = plugins && plugins->ready.Get() &&
      plugins->package_work.Get() != FilePlugins::PackageWork::Changing &&
      plugins->package_work.Get() != FilePlugins::PackageWork::Installing;
  const auto plugin_revision = plugins ? plugins->revision.Get() : 0;
  Lifecycle([=] {
    // A catalog revision can add factories to a previously empty mount. Release
    // the old sessions before attaching replacements, without depending on mount
    // itself (writing that state must not restart this lifecycle).
    if (mount.Get()) mount.Get()->Detach();
    mount = nullptr;
    if (ready.Get() && plugin_available) {
      mount = std::make_shared<EditorPluginMount>(plugins, editor);
    }
  }, ready, document_load_revision, plugin_available, plugin_revision, plugins, editor);
  Lifecycle([mount] {
    return [mount] { if (mount.Get()) mount.Get()->Detach(); };
  });
  Lifecycle([=] {
    if (editor_focused.Get() && options.active && options.available && !showing_find) {
      editor_service->focused_editor_key = [=](const KeyEvent& event) {
        if (!mount.Get()) return false;
        const bool handled = mount.Get()->HandleKey(event);
        plugin_key_revision = plugin_key_revision.Get() + 1;
        return handled;
      };
      return std::function<void()>([editor_service] { editor_service->focused_editor_key = {}; });
    }
    return std::function<void()>([] {});
  }, editor_focused.Get(), options.active, options.available, showing_find);

#endif
  ce::EditorOptions editor_options;
  editor_options.document = options.document;
  const auto& preferences = settings->Get().editor;
  editor_options.settings.editor_text_size = static_cast<float>(preferences.text_size);
  editor_options.settings.font_family = CodeFontFamily(preferences);
  editor_options.settings.read_only = options.read_only;
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  editor_options.settings.text_input_enabled = !mount.Get() || mount.Get()->TextInputEnabled();
  (void)plugin_key_revision.Get();
#endif
  editor_options.theme = ce::EditorTheme::FromThemeSpec(theme);
  const auto language = UseState(std::shared_ptr<const ce::LanguageConfiguration>{});
  const auto highlighter = UseState(std::shared_ptr<SourceHighlighter>{});
  const auto background = editor_options.theme->background_color;
  const auto syntax = settings->SyntaxFor(options.filename, options.language);
  const auto id = syntax ? syntax->name : options.language;
  Lifecycle([=] {
    language = std::make_shared<const ce::LanguageConfiguration>(ce::LanguageConfiguration{.language_id = id});
  }, id);
  Lifecycle([=] {
    highlighter = id == "text" ? nullptr : std::make_shared<SourceHighlighter>(editor, id, background, syntax);
  }, editor, id, background, syntax);
  editor_options.language_configuration = language.Get();
  if (const auto& provider = highlighter.Get()) editor_options.decoration_providers.push_back(provider);
  const auto tool = [&](const ImageResource& icon, StringVariant label, bool enabled, auto execute) {
    return IconButton(icon, label).OnClick(std::move(execute)).With(
        Enabled(options.available && !options.read_only && enabled), Tooltip(label), Frame{.min_height = 40.0F});
  };
  const auto position = cursor.Get();
  std::vector<StatusBarEntry> status_items{
      {.id="freeide.language", .text=id, .tooltip="File format / language", .right=true},
      {.id="freeide.position", .text=std::to_string(position.line+1)+":"+std::to_string(position.column+1),
       .tooltip="Line : column", .right=true},
  };
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  if (const auto instance=mount.Get()) for (const auto& item:instance->StatusItems()) {
    status_items.push_back({item.id,item.text,item.tooltip,item.icon,
        item.side==freeide::plugins::StatusBarSide::Right,item.priority,item.enabled,item.activate});
    for (const auto& action : item.actions) {
      status_items.back().actions.push_back({action.id, action.text, action.enabled, action.checked, action.activate});
    }
  }
#endif
  return Column {
    Row {
      tool(app::images::undo, l10n::undo, editor.CanUndo(), [editor] { editor.Undo(); }),
      tool(app::images::redo, l10n::redo, editor.CanRedo(), [editor] { editor.Redo(); }),
      Spacer().With(Grow()),

    }.With(Background(theme.colors.surface), CrossAlign(CrossAxisAlignment::Center)),
    Divider(),
    find_bar,
    ce::CodeEditor(editor, std::move(editor_options))
        .On<ce::EditorEvents::DocumentLoaded>([=] {
          ready = true;
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
          ++document_load_revision;
#endif
        })
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
        .On<ViewEvents::FocusChanged>([editor_focused](bool focused) { editor_focused = focused; })
        .On<ViewEvents::KeyIntercept>([=](const KeyEvent& event) {
          if (const auto instance = mount.Get(); instance && options.active && options.available) {
            const bool handled = instance->HandleKey(event);
            plugin_key_revision = plugin_key_revision.Get() + 1;
            return handled;
          }
          return false;
        })
#endif
        .On<ce::EditorEvents::TextChanged>([=](const ce::TextChangedEvent&) {
          if (const auto document = editor.GetDocument()) options.changed(document->GetText());
          ++revision;
        })
        .On<ce::EditorEvents::CursorChanged>([cursor](const ce::CursorChangedEvent& event) { cursor = event.cursor_position; })
        .With(options.focus, Grow(), Enabled(options.available),
              Semantics{.role = SemanticRole::TextField, .label = l10n::document_editor,
                        .value = options.document.GetText(), .identifier = "article-editor"}).Key("source-editor"),
    EditorStatusBar(std::move(status_items)).With(Frame{.min_height = 26.0F}),
  }.With(CrossAlign(CrossAxisAlignment::Stretch), Background(theme.colors.background));
}

} // namespace folio

View App() {
  const auto& settings = UseService<folio::SettingsStore>()->Get();
  const auto brightness = settings.theme == folio::system_theme ? UseSystemThemeBrightness() : ThemeBrightness::Light;
  const auto dispatch = UseState(folio::WorkbenchKeyHandler{});
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
  const auto editor_service = UseService<folio::EditorPluginService>();
#endif
  // The application root receives keys even when no child control owns focus.
  return Stack {
    Theme(folio::FolioTheme(folio::ResolveTheme(settings.theme, brightness), settings.ui_font_percent), folio::Workbench(dispatch)),
  }.On<ViewEvents::KeyIntercept>([=](const KeyEvent& event) {
#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
    if (event.key == Key::R && event.modifiers.control && !event.modifiers.alt && !event.modifiers.meta &&
        editor_service->focused_editor_key && editor_service->focused_editor_key(event)) return true;
#endif
    const auto& handler = dispatch.Get();
    return handler && handler(event);
  });
}

#ifndef FREEIDE_UI_TEST
const Application application{
    App,
    {
        .window = folio::FolioWindowOptions(),
        .show_debug_overlay = false,
        .application_hooks = {folio::InstallFolio},
        .window_hooks = {folio::InstallWorkbench},
    }
};
#endif
