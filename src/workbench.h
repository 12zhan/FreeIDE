#pragma once

#include <cstdint>

#include <huxerui/huxerui.h>
#include <huxerui/codeeditor.h>

namespace folio {

class WorkspaceStore;

enum class FindField { None, Query, Replacement };

struct FindPanelState {
  bool open = false;
  bool replace_open = false;
  FindField focused = FindField::None;
  std::uint64_t focus_request = 0;
  bool operator==(const FindPanelState&) const = default;
};

struct SourceEditorOptions {
  huxerui::codeeditor::Document document;
  std::string language;
  std::string filename;
  huxerui::State<FindPanelState> find;
  huxerui::ViewHandle focus;
  bool active;
  bool available;
  bool read_only;
  std::function<void(std::string)> changed;
};

huxerui::View SourceEditorPane(huxerui::codeeditor::EditorController editor, SourceEditorOptions options);
using WorkbenchKeyHandler = std::function<bool(const huxerui::KeyEvent&)>;
huxerui::View Workbench(huxerui::State<WorkbenchKeyHandler> dispatch);
huxerui::WindowOptions FolioWindowOptions();
void InstallFolio(huxerui::ApplicationContext& context);
void InstallFolioWithWorkspace(huxerui::ApplicationContext& context, std::shared_ptr<WorkspaceStore> store,
                               std::optional<huxerui::File> data_directory = {});
void InstallWorkbench(huxerui::WindowContext& context);

} // namespace folio
