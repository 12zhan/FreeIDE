#include <freeide_editor.h>
#include <freeide_settings_page.h>
#include <freeide_side_panel.h>
#include <huxerui/huxerui.h>
#include <huxerui/pluginkit/plugin.h>

#include <fstream>

namespace {
using namespace huxerui;
namespace fp = freeide::plugins;
namespace hpk = huxerui::pluginkit;

void Record(const hpk::PluginContext& context, const char* event) {
  (void)context.DataDirectory().CreateDirectories();
  std::ofstream(context.DataDirectory().Child("events.log").Path(), std::ios::app) << event << '\n';
}
void Activate(const hpk::PluginContext& context) { Record(context, "activate"); }
void Deactivate(const hpk::PluginContext& context) { Record(context, "deactivate"); }

class ModalEditor final : public fp::EditorExtension {
public:
  explicit ModalEditor(const hpk::PluginContext& context) : context_(context) { Record(context_, "editor-create"); }
  ~ModalEditor() override { Record(context_, "editor-destroy"); }
  void Attach(std::shared_ptr<fp::EditorSession> session) override {
    session_ = std::move(session);
    insert_ = false;
    session_->SetTextInputEnabled(false);
    PublishMode();
    // A valid encoded one-pixel image exercises an icon-only publication.
    static constexpr unsigned char png[] = {
      137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
      8,6,0,0,0,31,21,196,137,0,0,0,11,73,68,65,84,120,156,99,96,0,
      2,0,0,5,0,1,122,94,171,63,0,0,0,0,73,69,78,68,174,66,96,130
    };
    fp::StatusItem icon;
    icon.id = "icon";
    icon.tooltip = "Fixture icon action";
    icon.icon = ImageAsset::CopyEncoded(std::as_bytes(std::span(png)));
    icon.side = fp::StatusBarSide::Right;
    icon.activate = [this] { Record(context_, "status-icon-activate"); };
    if (!session_->PublishStatus(std::move(icon))) Record(context_, "status-publish-failed");
    Record(context_, "attach");
  }
  bool HandleKey(const KeyEvent& event) override {
    Record(context_, "key");
    if (event.type != KeyEventType::Down || !session_ || !session_->Alive()) return false;
    if (event.key == Key::Escape) {
      session_->CancelComposition();
      session_->SetTextInputEnabled(false);
      insert_ = false;
      PublishMode();
      return true;
    }
    if (insert_) return false;
    if (event.key == Key::I) {
      insert_ = true;
      session_->SetTextInputEnabled(true);
      PublishMode();
      return true;
    }
    if (event.key == Key::H) {
      auto cursor = session_->Cursor();
      if (cursor.column) --cursor.column;
      session_->Move(cursor);
      return true;
    }
    return !event.text.empty() || (event.key >= Key::A && event.key <= Key::Z);
  }
  std::string Status() const override { return insert_ ? "FIXTURE INSERT" : "FIXTURE NORMAL"; }
  void Detach() noexcept override {
    if (session_) {
      const bool inert = !session_->Alive() && session_->Text().empty() && !session_->Move({0, 0}) &&
          !session_->Replace({{0, 0}, {0, 0}}, "late") && !session_->SetTextInputEnabled(false) &&
          !session_->PublishStatus(fp::StatusItem{.id = "late", .text = "late"}) &&
          !session_->RemoveStatus("mode");
      Record(context_, inert ? "detach-inert" : "detach-live-session");
    }
    session_.reset();
  }
private:
  void PublishMode() {
    fp::StatusItem item;
    item.id = "mode";
    item.text = Status();
    item.tooltip = "Fixture editor mode";
    item.priority = 20;
    item.activate = [this] {
      Record(context_, "status-mode-activate");
      insert_ = !insert_;
      session_->SetTextInputEnabled(insert_);
      PublishMode();
    };
    if (!session_->PublishStatus(std::move(item))) Record(context_, "status-publish-failed");
  }
  const hpk::PluginContext& context_;
  std::shared_ptr<fp::EditorSession> session_;
  bool insert_ = false;
};

class Preferences final : public fp::SettingsPage {
public:
  explicit Preferences(const hpk::PluginContext& context) : context_(context) { Record(context_, "settings-create"); }
  ~Preferences() override { Record(context_, "settings-destroy"); }
  View Content() override {
    Record(context_, "settings-content");
    const auto value = value_;
    return Scope([value] {
      return Column{
          Text("Native fixture settings"),
          TextField(value.Get()).Label("Type preference").On<TextFieldEvents::Changed>([value](TextEditingValue next) {
            value = std::move(next);
          }).Key("fixture-settings-field"),
      }.With(CrossAlign(CrossAxisAlignment::Stretch));
    });
  }
private:
  const hpk::PluginContext& context_;
  State<TextEditingValue> value_{TextEditingValue{}};
};

class BottomPanel final : public fp::SidePanel {
public:
  explicit BottomPanel(const hpk::PluginContext& context) : context_(context) { Record(context_, "bottom-create"); }
  ~BottomPanel() override { Record(context_, "bottom-destroy"); }
  View Content() override {
    Record(context_, "bottom-content");
    return Text("Native bottom panel").Key("fixture-bottom-body");
  }
private:
  const hpk::PluginContext& context_;
};

constexpr auto BottomFactory = hpk::BindExtension<fp::SidePanel, BottomPanel>(fp::SidePanels);
constexpr auto EditorFactory = hpk::BindExtension<fp::EditorExtension, ModalEditor>(fp::EditorExtensions);
constexpr auto SettingsFactory = hpk::BindExtension<fp::SettingsPage, Preferences>(fp::SettingsPages);
} // namespace

HPK_EXPORT_PLUGIN(Activate, Deactivate, EditorFactory, SettingsFactory, BottomFactory)
