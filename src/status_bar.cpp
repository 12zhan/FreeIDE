#include "status_bar.h"
#include "settings.h"
#include <algorithm>

namespace folio {
namespace {
using namespace huxerui;
void Place(const std::shared_ptr<SettingsStore>& store, const std::string& id, const std::string& side) {
  auto value = store->Get();
  if (side.empty()) value.status_bar.positions.erase(id);
  else value.status_bar.positions[id] = side;
  store->Set(std::move(value));
}
std::vector<MenuEntry> ItemOptions(const StatusBarEntry& item, const std::shared_ptr<SettingsStore>& settings) {
  return {
    MenuItem("Move to left", [=] { Place(settings, item.id, "left"); }),
    MenuItem("Move to right", [=] { Place(settings, item.id, "right"); }),
    MenuItem("Hide", [=] { Place(settings, item.id, "hidden"); }),
    MenuItem("Restore default position", [=] { Place(settings, item.id, ""); }),
  };
}
std::vector<MenuEntry> ItemActions(const StatusBarEntry& item) {
  std::vector<MenuEntry> entries;
  for (const auto& action : item.actions) {
    auto entry = MenuItem(action.text, [activate = action.activate, enabled = item.enabled && action.enabled] {
      if (enabled && activate) activate();
    }).Enabled(item.enabled && action.enabled);
    if (action.checked) entry = std::move(entry).Checked(*action.checked);
    entries.emplace_back(std::move(entry));
  }
  return entries;
}
[[huxerui::composable]]
View StatusItemView(StatusBarEntry item, std::shared_ptr<SettingsStore> settings) {
  const auto menu = UseMenu();
  const auto anchor = UseViewHandle();
  Views content;
  if (item.icon) content.Add(Image(*item.icon).With(Frame{.width=13.0F,.height=13.0F}));
  content.Add(Text(item.text, TextRole::Label).With(FontSize(11.0F)));
  return Row{std::move(content)}.With(Spacing(4.0F), Padding(EdgeInsets::Symmetric(7.0F, 3.0F)),
      CrossAlign(CrossAxisAlignment::Center), anchor,
      Semantics{.role=SemanticRole::Button,.label=item.text,.identifier="status-"+item.id},
      Tooltip(item.tooltip.empty() ? item.text : item.tooltip),
      PointerCursor(PointerCursorKind::Hand))
    .OnClick([=] {
      if (!item.actions.empty()) menu.Show(anchor, ItemActions(item));
      else if (item.enabled && item.activate) item.activate();
      else menu.Show(anchor, ItemOptions(item, settings));
    })
    .On<ViewEvents::ContextMenuRequested>([=](Point point) { menu.ShowAt(point, ItemOptions(item, settings)); })
    .Key("status-"+item.id);
}
[[huxerui::composable]]
View StatusGroup(std::vector<StatusBarEntry> items, int limit, bool right, std::shared_ptr<SettingsStore> settings) {
  const auto menu = UseMenu();
  const auto anchor = UseViewHandle();
  const auto visible = std::min(items.size(), static_cast<std::size_t>(limit));
  Views children;
  for (std::size_t i=0;i<visible;++i) children.Add(StatusItemView(items[i], settings).Key(items[i].id));
  if (visible < items.size()) {
    children.Add(Text("⋯ " + std::to_string(items.size()-visible), TextRole::Label)
      .With(FontSize(11.0F), Padding(EdgeInsets::Symmetric(7.0F,3.0F)),anchor,
            Tooltip("More status items"), PointerCursor(PointerCursorKind::Hand),
            Semantics{.role=SemanticRole::Button,.label="More status items"})
      .OnClick([=] {
        std::vector<MenuEntry> entries;
        for (std::size_t i=visible;i<items.size();++i) {
          const auto item=items[i];
          const auto invoke=[=] { if (item.enabled && item.activate) item.activate(); };
          if (!item.actions.empty()) {
            if (item.icon) entries.emplace_back(MenuItem(*item.icon,item.text,ItemActions(item)).Enabled(item.enabled));
            else entries.emplace_back(MenuItem(item.text,ItemActions(item)).Enabled(item.enabled));
          } else if (item.icon) entries.emplace_back(MenuItem(*item.icon,item.text,invoke).Enabled(item.enabled));
          else entries.emplace_back(MenuItem(item.text,invoke).Enabled(item.enabled));
          entries.emplace_back(MenuItem("Configure " + item.text, ItemOptions(item,settings)));
        }
        menu.Show(anchor,std::move(entries));
      }).Key(right ? "status-more-right" : "status-more-left"));
  }
  return Row{std::move(children)}.With(CrossAlign(CrossAxisAlignment::Center));
}
}
[[huxerui::composable]]
huxerui::View EditorStatusBar(std::vector<StatusBarEntry> entries) {
  using namespace huxerui;
  const auto settings=UseService<SettingsStore>();
  const auto preferences=settings->Get().status_bar;
  const auto configure_entries=entries;
  std::vector<StatusBarEntry> left,right;
  auto sorted_entries=entries;
  std::stable_sort(sorted_entries.begin(),sorted_entries.end(),[](const auto& a,const auto& b){return a.priority>b.priority;});
  for (auto& item:sorted_entries) {
    const auto found=preferences.positions.find(item.id);
    if (found!=preferences.positions.end()) {
      if(found->second=="hidden") continue;
      item.right=found->second=="right";
    }
    (item.right ? right : left).push_back(std::move(item));
  }
  const auto menu=UseMenu();
  const auto& colors=UseTheme().colors;
  return Column{
    Divider(),
    Row{StatusGroup(std::move(left),preferences.left_limit,false,settings),Spacer().With(Grow()),
        StatusGroup(std::move(right),preferences.right_limit,true,settings)}
      .With(Frame{.min_height=25.0F},CrossAlign(CrossAxisAlignment::Center),Background(colors.surface))
      .OnClick([] {})
      .On<ViewEvents::ContextMenuRequested>([=](Point point) {
        std::vector<MenuEntry> entries;
        for (const bool side : {false,true}) {
          std::vector<MenuEntry> counts;
          for (const int count : {0,2,4,6,8,12}) counts.emplace_back(MenuItem(std::to_string(count),[=]{
            auto value=settings->Get();
            (side ? value.status_bar.right_limit : value.status_bar.left_limit)=count;
            settings->Set(std::move(value));
          }).Checked((side ? preferences.right_limit : preferences.left_limit)==count));
          entries.emplace_back(MenuItem(side ? "Right visible count" : "Left visible count",std::move(counts)));
        }
        for (const auto& item : configure_entries)
          entries.emplace_back(MenuItem("Configure " + item.text, ItemOptions(item,settings)));
        entries.emplace_back(MenuItem("Restore all positions",[=]{auto value=settings->Get();value.status_bar.positions.clear();settings->Set(std::move(value));}));
        menu.ShowAt(point,std::move(entries));
      }),
  }.Key("editor-status-bar");
}
} // namespace folio
