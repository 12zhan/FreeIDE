#include "editor_plugins.h"

#ifdef FREEIDE_HAS_DESKTOP_PLUGINS
#include <freeide_editor.h>
#include <huxerui/huxerui.h>
#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace folio {
namespace ce = huxerui::codeeditor;
namespace fp = freeide::plugins;

class EditorPluginMount::Session final : public fp::EditorSession,
    public std::enable_shared_from_this<Session> {
public:
  Session(ce::EditorController editor, std::string package, std::weak_ptr<EditorHandle> handle)
      : editor_(std::move(editor)), package_(std::move(package)), handle_(std::move(handle)) {}
  bool Alive() const override { return alive_ && editor_.GetDocument().has_value(); }
  bool ReadOnly() const override {
    const auto handle = editor_.GetSettings();
    const auto settings = handle ? handle->Get() : std::nullopt;
    return !Alive() || !settings || settings->read_only;
  }
  std::string Text() const override { const auto d = Alive() ? editor_.GetDocument() : std::nullopt; return d ? d->GetText() : ""; }
  std::string Line(std::size_t index) const override { const auto d = Alive() ? editor_.GetDocument() : std::nullopt; return d ? d->GetLineText(index) : ""; }
  std::size_t LineCount() const override { const auto d = Alive() ? editor_.GetDocument() : std::nullopt; return d ? d->GetLineCount() : 0; }
  fp::EditorPosition Cursor() const override {
    const auto p = Alive() ? editor_.GetCursorPosition() : std::nullopt;
    return p ? fp::EditorPosition{p->line, p->column} : fp::EditorPosition{};
  }
  bool Move(fp::EditorPosition p) override { return Alive() && editor_.GotoPosition({p.line, p.column}); }
  std::optional<fp::EditorRange> Selection() const override {
    const auto r = Alive() ? editor_.GetSelection() : std::nullopt;
    if (!r) return {};
    return fp::EditorRange{{r->start.line, r->start.column}, {r->end.line, r->end.column}};
  }
  bool Select(fp::EditorRange r) override { return Alive() && editor_.SetSelection({{r.start.line,r.start.column},{r.end.line,r.end.column}}); }
  bool Replace(fp::EditorRange r, std::string text) override {
    return Alive() && !ReadOnly() && editor_.ReplaceText({{r.start.line,r.start.column},{r.end.line,r.end.column}}, std::move(text));
  }
  bool Undo() override { return Alive() && !ReadOnly() && editor_.Undo(); }
  bool Redo() override { return Alive() && !ReadOnly() && editor_.Redo(); }
  bool Copy() override { return Alive() && editor_.CopyToClipboard(); }
  bool Paste() override { return Alive() && !ReadOnly() && editor_.PasteFromClipboard(); }
  bool IsComposing() const override { return Alive() && editor_.IsComposing(); }
  bool CancelComposition() override { return Alive() && editor_.CancelComposition(); }
  bool SetTextInputEnabled(bool enabled) override {
    if (!Alive()) return false;
    const auto handle = editor_.GetSettings();
    auto settings = handle ? handle->Get() : std::nullopt;
    if (!settings) return false;
    settings->text_input_enabled = enabled;
    if (!handle->Apply(*settings)) return false;
    input_enabled_ = enabled;
    return true;
  }
  bool PublishStatus(fp::StatusItem item) override {
    if (!Alive() || !fp::detail::IsIdentity(item.id) || item.text.size() > 128 ||
        item.tooltip.size() > 512 ||
        (item.side != fp::StatusBarSide::Left && item.side != fp::StatusBarSide::Right) ||
        (!items_.contains(item.id) && items_.size() >= 32) || item.actions.size() > 16) return false;
    std::set<std::string, std::less<>> action_ids;
    for (const auto& action : item.actions) {
      if (!fp::detail::IsIdentity(action.id) || action.text.size() > 128 ||
          !action_ids.insert(action.id).second) return false;
    }
    const auto id = item.id;
    items_.insert_or_assign(id, std::move(item));
    RefreshStatuses();
    return true;
  }
  bool RemoveStatus(std::string_view id) override {
    if (!Alive() || !fp::detail::IsIdentity(id)) return false;
    const auto found = items_.find(id);
    if (found == items_.end()) return false;
    items_.erase(found);
    RefreshStatuses();
    return true;
  }
  std::vector<EditorStatusItem> StatusItems() const {
    (void)status_revision_.Get();
    return status_items_;
  }
  void Invalidate() {
    (void)SetTextInputEnabled(true);
    alive_ = false;
    // Destroy plugin callbacks while the mount still owns the extension handle.
    items_.clear();
    status_items_.clear();
    ++status_revision_;
  }
  bool InputEnabled() const { return input_enabled_; }
private:
  void RefreshStatuses() {
    std::vector<EditorStatusItem> entries;
    for (const auto& [id, item] : items_) {
      // Copy data fields individually: plugin callbacks never escape this session.
      EditorStatusItem entry{package_ + ":" + id, item.text, item.tooltip, item.icon,
          item.side, item.priority, item.enabled, {}};
      if (item.activate) entry.activate = [weak = weak_from_this(), id] {
        if (const auto session = weak.lock()) session->Activate(id);
      };
      for (const auto& action : item.actions) {
        fp::StatusAction wrapped{action.id, action.text, action.enabled, action.checked, {}};
        if (action.activate) wrapped.activate = [weak = weak_from_this(), id, action_id = action.id] {
          if (const auto session = weak.lock()) session->ActivateAction(id, action_id);
        };
        entry.actions.push_back(std::move(wrapped));
      }
      entries.push_back(std::move(entry));
    }
    status_items_ = std::move(entries);
    ++status_revision_;
  }
  void Activate(const std::string& id) {
    // A callback can synchronously close its editor. Pin the handle until the
    // local callback copy is destroyed, even if Detach clears mount ownership.
    const auto pin = handle_.lock();
    if (!pin || !Alive()) return;
    const auto found = items_.find(id);
    if (found == items_.end() || !found->second.enabled || !found->second.activate) return;
    auto callback = found->second.activate;
    try { callback(); }
    catch (...) { (void)RemoveStatus(id); }
  }
  void ActivateAction(const std::string& id, const std::string& action_id) {
    // Pin before copying plugin code so callback destruction precedes unload,
    // including when the action synchronously closes or republishes its editor.
    const auto pin = handle_.lock();
    if (!pin || !Alive()) return;
    const auto found = items_.find(id);
    if (found == items_.end() || !found->second.enabled) return;
    const auto& actions = found->second.actions;
    const auto action = std::find_if(actions.begin(), actions.end(), [&](const auto& candidate) {
      return candidate.id == action_id;
    });
    if (action == actions.end() || !action->enabled || !action->activate) return;
    auto callback = action->activate;
    try { callback(); }
    catch (...) { (void)RemoveStatus(id); }
  }
  ce::EditorController editor_;
  std::string package_;
  std::weak_ptr<EditorHandle> handle_;
  std::map<std::string, fp::StatusItem, std::less<>> items_;
  std::vector<EditorStatusItem> status_items_;
  huxerui::State<std::uint64_t> status_revision_{0};
  bool alive_ = true;
  bool input_enabled_ = true;
};

EditorPluginMount::EditorPluginMount(std::shared_ptr<FilePlugins> plugins, ce::EditorController editor) {
  auto candidates = plugins->CreateEditorExtensions();
  for (auto& [package, candidate] : candidates) {
    auto session = std::make_shared<Session>(editor, package, candidate);
    try {
      (*candidate)->Attach(session);
      handles_.push_back(candidate);
      sessions_.push_back(std::move(session));
    } catch (...) {
      try { throw; }
      catch (const std::exception& error) { plugins->startup_error = error.what(); }
      catch (...) { plugins->startup_error = "Editor extension failed to attach"; }
      session->Invalidate();
      try { (*candidate)->Detach(); } catch (...) {}
    }
  }
}
EditorPluginMount::~EditorPluginMount() { Detach(); }
void EditorPluginMount::Detach() {
  for (const auto& session : sessions_) session->Invalidate();
  for (auto& handle : handles_) {
    try { (*handle)->Detach(); } catch (...) {}
  }
  handles_.clear();
}
bool EditorPluginMount::HandleKey(const huxerui::KeyEvent& event) {
  for (const auto& handle : handles_) {
    try { if ((*handle)->HandleKey(event)) return true; }
    catch (...) { Detach(); return false; }
  }
  return false;
}
std::string EditorPluginMount::Status() const {
  for (const auto& handle : handles_) {
    try { return (*handle)->Status(); } catch (...) {}
  }
  return {};
}
std::vector<EditorStatusItem> EditorPluginMount::StatusItems() const {
  std::vector<EditorStatusItem> entries;
  for (const auto& session : sessions_) {
    auto published = session->StatusItems();
    entries.insert(entries.end(), std::make_move_iterator(published.begin()),
        std::make_move_iterator(published.end()));
  }
  std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) {
    if (left.side != right.side) return left.side < right.side;
    if (left.priority != right.priority) return left.priority > right.priority;
    return left.id < right.id;
  });
  return entries;
}
bool EditorPluginMount::TextInputEnabled() const {
  return std::all_of(sessions_.begin(), sessions_.end(), [](const auto& session) {
    return session->InputEnabled();
  });
}

namespace {
struct SettingsMount {
  std::shared_ptr<SettingsPageHandle> handle;
  huxerui::View content;
};
}

[[huxerui::composable]]
huxerui::View PluginSettingsContent(std::shared_ptr<FilePlugins> plugins, std::string id) {
  using namespace huxerui;
  const auto mounted = UseState(std::shared_ptr<SettingsMount>{});
  const auto error = UseState(std::string{});
  const auto revision = plugins ? plugins->revision.Get() : 0;
  const bool available = plugins && plugins->ready.Get() &&
      plugins->package_work.Get() != FilePlugins::PackageWork::Changing &&
      plugins->package_work.Get() != FilePlugins::PackageWork::Installing;
  Lifecycle([=] {
    mounted = nullptr;
    error = std::string{};
    if (!available) return;
    try {
      auto handle = plugins->CreateSettingsPage(id);
      if (handle) mounted = std::make_shared<SettingsMount>(SettingsMount{handle, (*handle)->Content()});
    } catch (const std::exception& failure) { error = failure.what(); }
  }, available, revision, id);
  const auto instance = mounted.Get();
  return instance ? View(Scope([instance] { return instance->content; }))
                  : View(Text(error->empty() ? "Plugin settings are unavailable during package changes." : error.Get()));
}

} // namespace folio
#endif
