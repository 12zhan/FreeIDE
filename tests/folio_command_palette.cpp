#include <huxerui/huxerui.h>
#include <huxerui/testing/ui_test.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <thread>

#include "../examples/preview/src/attachments.h"
#include "../examples/preview/src/document_library.h"
#include "../examples/preview/src/drop_copy.h"
#include "../examples/preview/src/drop_feedback.h"
#include "../examples/preview/src/file_open.h"
#include "../examples/preview/src/settings.h"
#include "../examples/preview/src/web_url.h"
#include "../examples/preview/src/workbench.h"
#include "../examples/preview/src/workspace_store.h"
#include "../src/editor_clipboard.h"
#include "folio_test_resources.h"

using namespace huxerui;
using namespace huxerui::testing;
using namespace std::chrono_literals;
using folio::test::PackageResources;

View App();

namespace {

void Check(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void WaitForFixtureWithMessage(UiTest& ui, const std::function<bool()>& check, const char* failure) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  do {
    ui.Pump(16ms);
    if (check()) {
      return;
    }
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  Check(false, failure);
}

void WaitForFixture(UiTest& ui, const std::function<bool()>& check,
                    std::source_location caller = std::source_location::current()) {
  const auto failure = std::string("Timed out in ") + caller.function_name() + ":" + std::to_string(caller.line());
  WaitForFixtureWithMessage(ui, check, failure.c_str());
}

void Send(UiTest& ui, std::initializer_list<TextInputCommand> commands) {
  const auto active = ui.ActiveTextInput();
  Check(active.has_value(), "A text input client is active");
  Check(ui.SendTextInput({active->session_id, commands}).result_code == TextInputResultCode::Ok,
        "The text input client accepted the commands");
  ui.Pump();
}

void DesktopDropTargets() {
  using folio::DropArea;
  folio::DropLayout layout;
  int editor = 0, tree = 0, folder = 0, file = 0, read_only = 0;
  layout.Set(&editor, {{.kind = DropArea::Kind::Editor, .editor = 3}, {250, 40, 600, 450}});
  layout.Set(&tree, {{DropArea::Kind::TreeViewport}, {0, 100, 250, 350}});
  layout.Set(&folder, {{DropArea::Kind::Directory, 7}, {20, 105, 230, 30}});
  layout.Set(&file, {{DropArea::Kind::FileRow, 7}, {40, 135, 210, 30}});
  layout.Set(&read_only, {{DropArea::Kind::Directory, 8, false}, {20, 165, 230, 30}});
  const auto edit = layout.Hit({400, 200});
  const auto copy = layout.Hit({8, 145});
  Check(edit && edit->area.kind == DropArea::Kind::Editor && edit->area.editor == 3 &&
            edit->placement == DockPlacement::TabAfter, "A center drop opens in the targeted editor group");
  const auto left = layout.Hit({270, 240});
  const auto right = layout.Hit({830, 240});
  const auto top = layout.Hit({540, 52});
  const auto bottom = layout.Hit({540, 470});
  Check(left && left->placement == DockPlacement::Left && left->bounds == Rect{250, 40, 300, 450} &&
            right && right->placement == DockPlacement::Right && right->bounds == Rect{550, 40, 300, 450} &&
            top && top->placement == DockPlacement::Top && top->bounds == Rect{250, 40, 600, 225} &&
            bottom && bottom->placement == DockPlacement::Bottom && bottom->bounds == Rect{250, 265, 600, 225},
        "Editor edges preview the half-pane where the split will open");
  const auto folder_drop = layout.Hit({270, 240}, false);
  Check(folder_drop && folder_drop->placement == DockPlacement::TabAfter &&
            folder_drop->bounds == Rect{250, 40, 600, 450}, "Folder drops preview the pane without splitting");
  Check(copy && copy->area.directory == 7 && copy->bounds == Rect{0, 105, 250, 30},
        "Dropping on a file row highlights and targets its parent directory");
  Check(!layout.Hit({8, 175}) && !layout.Hit({8, 75}), "Read-only folders and clipped rows reject drops");
  layout.Erase(&tree);
  Check(!layout.Hit({8, 115}), "Unmounted file trees cannot receive drops");

  int strip = 0, first_tab = 0, last_tab = 0;
  layout.Set(&strip, {{.kind = DropArea::Kind::EditorTabStrip, .editor = 3}, {250, 5, 600, 34}});
  layout.Set(&first_tab, {{.kind = DropArea::Kind::EditorTab, .editor = 3, .group_anchor = 3}, {220, 5, 176, 34}});
  layout.Set(&last_tab, {{.kind = DropArea::Kind::EditorTab, .editor = 4, .group_anchor = 3}, {397, 5, 176, 34}});
  const auto before_tab = layout.HitTab({255, 20});
  const auto after_tab = layout.HitTab({690, 20});
  Check(before_tab && before_tab->area.editor == 3 && before_tab->placement == DockPlacement::TabBefore &&
            before_tab->bounds == Rect{250, 5, 3, 34}, "Tab drops respect the scroll viewport");
  Check(after_tab && after_tab->area.editor == 4 && after_tab->placement == DockPlacement::TabAfter,
        "Dropping in empty tab strip space appends to its group");
  Check(!layout.HitTab({240, 20}) && !layout.Hit({255, 20}),
        "Hidden tabs and file drags cannot target tab insertion zones");
}

void DesktopDropCopies(const File& root) {
  const auto source = root.Child("source");
  const auto target = root.Child("target");
  const auto file = source.Child("sample.cpp");
  const auto folder = source.Child("folder");
  Check(folder.Child("sub").CreateDirectories() && target.CreateDirectories() &&
            file.WriteString("int x;\n") && folder.Child("sub").Child("note.txt").WriteString("hello"),
        "Create drop fixtures");
  bool finished = false;
  std::string failure;
  const Application app([] { return View{}; }, {.application_hooks = {[&](ApplicationContext&) {
    UseApplicationTaskScope().Launch([&]() -> Task<void> {
      try {
        const folio::FileSource writable(target, FileType::Directory, true);
        Check((co_await folio::CopyDroppedPath(writable, file)).Succeeded(), "Copy an ordinary file");
        Check((co_await folio::CopyDroppedPath(writable, folder)).Succeeded(), "Copy a nested directory");
        const auto duplicate = co_await folio::CopyDroppedPath(writable, file);
        Check(!duplicate.Succeeded() && duplicate.Error().code == IoErrorCode::AlreadyExists, "Reject existing files");
        const auto overlap = co_await folio::CopyDroppedPath({folder.Child("sub"), FileType::Directory, true}, folder);
        Check(!overlap.Succeeded(), "Reject a recursive copy into the source tree");
        const auto denied = co_await folio::CopyDroppedPath({target, FileType::Directory, false}, file);
        Check(!denied.Succeeded() && denied.Error().code == IoErrorCode::PermissionDenied, "Respect read-only grants");
      } catch (const std::exception& error) {
        failure = error.what();
      }
      finished = true;
    });
  }}});
  UiTest ui(app);
  WaitForFixture(ui, [&] { return finished; });
  Check(failure.empty(), failure.c_str());
  Check(target.Child("sample.cpp").ReadString().Value() == "int x;\n" &&
            target.Child("folder").Child("sub").Child("note.txt").ReadString().Value() == "hello" && file.IsFile(),
        "Copied entries retain their data and leave the sources in place");
}

void FileOpenRouting(const File& root) {
  Check(root.CreateDirectories(), "Create file-opening fixtures");
  const auto plain = root.Child("notes.TXT");
  const auto unknown = root.Child("config.custom");
  const auto empty = root.Child("empty.txt");
  const auto json = root.Child("settings.json");
  const auto rich = root.Child("article.json");
  const auto markdown = root.Child("README.MD");
  const auto malformed_json = root.Child("draft.json");
  const auto pdf = root.Child("sample.PDF");
  const auto binary = root.Child("sample.unknown");
  const auto rich_text = folio::Codec(folio::DocumentFormat::Json).Export(huxerui::richeditor::RichDocument{});
  Check(rich_text.text && plain.WriteString("hello\n") && unknown.WriteString("key=value\n") && empty.WriteString("") &&
            json.WriteString("{\"version\":1,\"blocks\":[],\"editor\":true}") && rich.WriteString(*rich_text.text) &&
            markdown.WriteString("# Source \r\n\r\n<div>no conversion</div>\r\n") &&
            malformed_json.WriteString("{\n") && pdf.WriteString("%PDF-1.7\n") &&
            binary.WriteBytes(Bytes{std::byte{0x41}, std::byte{0x00}, std::byte{0x42}}),
        "Write file-opening fixtures");
  bool finished = false;
  std::string failure;
  const Application app([] { return View{}; }, {.application_hooks = {[&](ApplicationContext&) {
    UseApplicationTaskScope().Launch([&]() -> Task<void> {
      try {
        for (const auto& text : {plain, unknown, empty, json, rich, markdown, malformed_json}) {
          const auto result = co_await folio::ResolveFileOpen({text, FileType::File, false});
          Check(result.Succeeded() && result.Value() && result.Value()->format == folio::DocumentFormat::Source &&
                    result.Value()->Text() == text.ReadString().Value(), "Open ordinary text without a highlighting rule");
        }
        for (const auto& external : {pdf, binary}) {
          const auto result = co_await folio::ResolveFileOpen({external, FileType::File, false});
          Check(result.Succeeded() && !result.Value(), "Route non-text files to the system");
        }
      } catch (const std::exception& error) {
        failure = error.what();
      }
      finished = true;
    });
  }}});
  UiTest ui(app);
  WaitForFixture(ui, [&] { return finished; });
  Check(failure.empty(), failure.c_str());
}

void WebUrls() {
  for (const std::string_view source : {"HTTP://example.test/photo.png", "https://example.test/a%20b#details"}) {
    const auto url = folio::ParseWebUrl(source);
    Check(url && url->ToString() == source, "Absolute HTTP and HTTPS URLs keep their original spelling");
  }
  for (const std::string_view source : {"attachments/photo.png", "//example.test/photo.png", "https:///photo.png",
                                        "https:photo.png", "ftp://example.test/photo.png", "https://example.test/%xx"}) {
    Check(!folio::ParseWebUrl(source), "Only valid absolute HTTP and HTTPS URLs can open in the browser");
  }
  const auto remote = folio::Codec(folio::DocumentFormat::Markdown).Import("![Photo](HtTpS://example.test/photo.png)");
  const auto local = folio::Codec(folio::DocumentFormat::Markdown).Import("![Photo](attachments/photo.png)");
  Check(remote.document && !folio::HasLocalAttachments(*remote.document) &&
            local.document && folio::HasLocalAttachments(*local.document),
        "Attachment discovery uses the same HTTP and HTTPS policy as browser links");
}

void ClipboardAttachmentFlow(const File& directory) {
  using namespace huxerui::richeditor;
  const auto source = directory.Child("source");
  const auto target = directory.Child("target");
  const auto destination = directory.Child("saved");
  const auto photo_bytes = Bytes{std::byte{0x89}, std::byte{0x50}, std::byte{0x4e}, std::byte{0x47}};
  const auto original_attachment = source.Child("attachments").Child("photo.png");
  Check(original_attachment.Parent()->CreateDirectories() && original_attachment.WriteBytes(photo_bytes),
        "Write clipboard attachment fixture");
  const auto document = RichDocument::Create({
      Block(BlockData{.kind = BlockKind::Image, .image = ImageBlockData{"attachments/photo.png", "Photo", ""}}),
      Block(BlockData{.text = "\xef\xbf\xbc", .inline_objects = {{0,
          InlineImage({"attachments/photo.png", "Inline photo", ""})}}}),
  });
  auto result = std::make_shared<std::string>();
  const auto transfer = [=]() -> Task<void> {
    try {
      using huxerui::richeditor::detail::ClipboardAttachmentReferences;
      using huxerui::richeditor::detail::RebaseClipboardFragment;
      const auto from = folio::ClipboardAttachmentsFor({}, {folio::FileSource(source, FileType::Directory, false)});
      const auto to = folio::ClipboardAttachmentsFor(target, {});
      const auto references = ClipboardAttachmentReferences(document);
      auto small = co_await from->read(references, photo_bytes.size() - 1);
      Check(!small.Succeeded() && small.Error().code == IoErrorCode::TooLarge, "Enforce the attachment budget");
      auto read = co_await from->read(references, photo_bytes.size());
      Check(read.Succeeded() && read.Value().size() == 1 && read.Value().at("attachments/photo.png") == photo_bytes,
            "Copy one attachment shared by a block image and an inline image from the source grant");
      Check(co_await original_attachment.DeleteAsync(), "Remove the original before pasting");
      auto invalid = co_await to->stage({{"../photo.png", photo_bytes}});
      Check(!invalid.Succeeded(), "Reject invalid clipboard attachment references");
      {
        auto discarded = co_await to->stage(read.Value());
        Check(discarded.Succeeded() && target.Child("attachments").ListChildren().Value().size() == 1,
              "Stage bytes before inserting a fragment");
      }
      Check(target.Child("attachments").ListChildren().Value().empty(), "Clean up attachments after an abandoned paste");
      auto pasted = co_await to->stage(std::move(read.Value()));
      Check(pasted.Succeeded(), "Stage the data independently of the source file");
      const auto fragment = RebaseClipboardFragment({document}, pasted.Value().DestinationReferences());
      Check(fragment.has_value(), "Apply staged references to the clipboard fragment");
      const auto& content = fragment->content;
      const auto& reference = content.Blocks().front().Data().image->source;
      Check(reference.starts_with("attachments/paste-") &&
                content.Blocks()[1].Data().inline_objects.front().data.attachments.front().source == reference,
            "Rebase block and inline attachments to the same collision-safe destination");
      pasted.Value().Commit();
      const auto encoded = folio::Codec(folio::DocumentFormat::Json).Export(content);
      auto saved = co_await folio::WriteLibraryPackage(destination, *encoded.text, target, {}, content);
      const auto name = reference.substr(std::string_view("attachments/").size());
      Check(saved.Succeeded() && destination.Child("attachments").Child(name).ReadBytes().Value() == photo_bytes,
            "Saving a document writes its pasted attachments with relative references");
      *result = "passed";
    } catch (const std::exception& error) {
      *result = error.what();
    }
  };
  const Application app([]() -> View { return {}; }, {
      .application_hooks = {[transfer](ApplicationContext&) {
        UseApplicationTaskScope().Launch(transfer);
      }},
  });
  UiTest ui(app);
  WaitForFixture(ui, [&] { return !result->empty(); });
  Check(*result == "passed", result->c_str());
}

void DocumentLinks() {
  using namespace folio;
  const auto link = ParseDocumentLink("../%E6%8C%87%E5%8D%97/Deploy%20%231.md#%E5%AE%89%E8%A3%85-1");
  const std::vector<std::string> source{"notes", "Index.md"};
  Check(link && link->anchor == "安装-1" &&
            ResolveDocumentLinkPath(source, *link) == std::vector<std::string>{"指南", "Deploy #1.md"},
        "Relative links decode each URL component exactly once");
  Check(!ResolveDocumentLinkPath(std::span(source).last(1), *link), "A link cannot walk above its source folder");
  for (const std::string_view target : {"//example.test/Notes.md", "/Notes.md", "file:Notes.md",
                                       "x%2FNotes.md", "%5cNotes.md", "Notes.md?mode=read", "Notes.md#%FF",
                                       "Image.png", "#"}) {
    Check(!ParseDocumentLink(target), "Unsupported or malformed targets are not document links");
  }
  const auto document = Codec(DocumentFormat::Markdown).Import(
      "# **安装**！ Guide\n\n> ## 安装 Guide\n\n# 安装 Guide-1\n\n# 安装 Guide\n").document;
  Check(document.has_value(), "The anchor fixture imports with strict Markdown");
  const auto headings = DocumentHeadings(*document);
  Check(headings.size() == 4 && headings[0].anchor == "安装-guide" && headings[1].anchor == "安装-guide-1" &&
            headings[2].anchor == "安装-guide-1-1" && headings[3].anchor == "安装-guide-2",
        "Anchors use visible text, include nested headings, and avoid collisions");
  const auto linked = Codec(DocumentFormat::Markdown).Import(
      "[Local](#安装) and [Deploy](<../指南/Deploy%20Guide.md#安装-1>)").document;
  Check(linked.has_value(), "Markdown imports both kinds of document link");
  for (const auto format : {DocumentFormat::Markdown, DocumentFormat::Json}) {
    const auto& codec = Codec(format);
    const auto saved = codec.Export(*linked);
    Check(saved.text && codec.Import(*saved.text).document == linked, "Both codecs preserve link targets exactly");
  }
}

void WorkspaceStorage(const File& directory) {
  using namespace folio;
  const auto folder = directory.Child("Project");
  const auto saved = WorkspaceRecord{
      .active_window = "second",
      .windows = {
          {.id = "first",
           .folders = {{1, "Project", {folder.Path(), true}}},
           .tabs = {{.id = 10, .name = "Outline.md", .location = {folder.Child("Outline.md").Path(), false},
                     .attachments = {folder.Path(), true}, .folder = 1, .relative = {"Outline.md"}},
                    {.id = 12, .name = "Notes.md", .folder = 1, .relative = {"Meeting", "Notes.md"}}},
           .selected = 12, .sidebar_width = 310.0F, .sidebar_visible = false, .showing_outline = true,
           .left_panel = "freeide.example.side-panel:counter-left", .right_panel = "freeide.example.side-panel:counter-right",
           .right_panel_width = 250.0F},
          {.id = "second", .folders = {{1, "Shared", {}}},
           .tabs = {{.id = 16, .name = "article.json", .package = "Shared draft"}}, .selected = 16},
      },
      .recent = {{"recent-project", "Project", {folder.Path(), true}, RecentKind::Folder},
                 {"recent-note", "Outline.md", {folder.Child("Outline.md").Path(), false}}},
  };
  WorkspaceStore store(directory);
  Check(store.Get().windows.empty(), "A missing workspace starts empty");
  store.Set(saved);
  Check(!store.WriteFailed() && WorkspaceStore(directory).Get() == saved,
        "Workspace storage preserves ordered windows and tabs, local paths, and opaque grants");

  auto remaining = saved;
  remaining.windows.pop_back();
  remaining.active_window = remaining.windows.front().id;
  store.Set(remaining);
  Check(WorkspaceStore(directory).Get() == remaining && !directory.Child("workspace.json.tmp").Stat().Succeeded(),
        "The saved workspace is replaced and its staging file is removed");

  const auto file = directory.Child("workspace.json");
  auto text = file.ReadString().Value();
  auto legacy = nlohmann::json::parse(text);
  legacy.erase("recent");
  legacy["windows"][0]["tabs"][0].erase("reading_position");
  Check(file.WriteString(legacy.dump()), "Write a workspace saved before recent locations existed");
  const auto migrated = WorkspaceStore(directory).Get().recent;
  Check(migrated.size() == 1 && migrated.front().kind == RecentKind::Folder && migrated.front().name == "Project",
        "A previously mounted folder is migrated into the recent list");
  Check(!WorkspaceStore(directory).Get().windows.front().tabs.front().reading_position,
        "A workspace written before reading positions starts at the document top");
  const auto relative = text.find("\"Meeting\"");
  Check(relative != std::string::npos, "The nested folder path is stored as components");
  text.replace(relative, std::string_view("\"Meeting\"").size(), "\"..\"");
  Check(file.WriteString(text) && WorkspaceStore(directory).Get().windows.empty(),
        "A corrupt relative path is rejected");
  Check(file.WriteString(R"({"version":2,"windows":[{"id":"future"}]})") &&
            WorkspaceStore(directory).Get().windows.empty(),
        "An unknown workspace version starts empty");
}

[[huxerui::composable]]
View WorkspaceFixture() {
  const auto window = UseWindow();
  return Column {App().With(Grow()), Button("Request window close").OnClick([window] { window.Close(); })};
}

void LocaleKeepsEditorMounted(const File& directory, const char* package_path) {
  using namespace folio;
  const auto file = directory.Child("Unsaved.cpp");
  Check(directory.CreateDirectories() && file.WriteString("int original;\n"), "Write the locale switch fixture");
  std::shared_ptr<SettingsStore> settings;
  const Application app(App, {
      .show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        store->Set({.active_window = "locale", .windows = {{.id = "locale", .tabs = {{.id = 1,
            .name = file.Name(), .location = {file.Path(), true}}}, .selected = 1}}});
        InstallFolioWithWorkspace(context, std::move(store), directory);
        settings = UseService<SettingsStore>();
      }},
      .window_hooks = {InstallWorkbench},
  });
  UiTest ui(app, {.viewport = {920, 680}, .resources = {.locale = Locale::FromLanguageTag("en")},
                  .resource_provider = std::make_shared<PackageResources>(package_path)});
  const auto article = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
  WaitForFixture(ui, [&] { return article.Exists() && article.One().value == "int original;\n"; });
  ui.Find(UiSelector::Key("source-editor")).Tap();
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "draft"}});
  const auto draft = article.One().value;
  Check(draft.find("draft") != std::string::npos, "The fixture has an unsaved edit");
  const auto file_actions = [&](std::string_view label) {
    return ui.FindSemantics(UiSemanticSelector::Label(std::string(label))).One().id;
  };
  const auto workbench_control = file_actions("File actions");
  for (const auto& [language, label] : {std::pair{"zh", "文件操作"}, std::pair{"", "File actions"}}) {
    auto next = settings->Get();
    next.language = language;
    settings->Set(std::move(next));
    ui.Pump(200ms);
    Check(article.One().value == draft, "A locale change keeps the unsaved draft");
    Check(file_actions(label) == workbench_control, "A locale change updates labels without remounting the workbench");
  }
}

void WorkspaceRestoreFlow(const File& directory, const char* package_path) {
  using namespace folio;
  const auto document = directory.Child("Notes.md");
  const auto missing = directory.Child("Missing.md");
  Check(directory.CreateDirectories() && document.WriteString("# Restored heading\n\nRestored body."),
        "Write the saved document fixture");
  const WorkspaceRecord initial{
      .active_window = "workbench",
      .windows = {{.id = "workbench", .tabs = {{.id = 1, .name = document.Name(), .location = {document.Path(), false}},
                                               {.id = 2, .name = missing.Name(), .location = {missing.Path(), false}}},
                   .selected = 2}},
  };
  bool seed = true;
  const Application app(WorkspaceFixture, {
      .show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        if (seed) {
          store->Set(initial);
          seed = false;
        }
        InstallFolioWithWorkspace(context, std::move(store));
      }},
      .window_hooks = {InstallWorkbench},
  });
  const auto options = UiTestOptions{.viewport = {360, 640},
                                     .resource_provider = std::make_shared<PackageResources>(package_path)};
  const auto window_count = [&] {
    return nlohmann::json::parse(directory.Child("workspace.json").ReadString().Value()).at("windows").size();
  };
  {
    UiTest ui(app, options);
    const auto pending = ui.FindSemantics(UiSemanticSelector::Identifier("restore-document"));
    WaitForFixture(ui, [&] { return pending.Exists(); });
    Check(ui.FindSemantics(UiSemanticSelector::Label("Missing.md, switch document")).Exists(),
          "The selected missing document stays in its tab");
  }
  {
    UiTest ui(app, options);
    const auto pending = ui.FindSemantics(UiSemanticSelector::Identifier("restore-document"));
    WaitForFixture(ui, [&] { return pending.Exists(); });
    const auto switcher = ui.FindSemantics(UiSemanticSelector::Identifier("document-switcher"));
    const auto center = [](const UiSemanticQuery& target) {
      const auto bounds = target.One().bounds;
      return Point{bounds.x + bounds.width / 2, bounds.y + bounds.height / 2};
    };
    ui.TapAt(center(switcher));
    const auto notes = ui.FindSemantics(UiSemanticSelector::Label("Notes.md"));
    WaitForFixture(ui, [&] { return notes.Exists(); });
    ui.TapAt(center(notes));
    const auto article = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
    WaitForFixture(ui, [&] { return article.Exists(); });
    Check(article.One().value == "# Restored heading\n\nRestored body.", "The local document reopens with its disk contents");
    ui.Pump(400ms);
    ui.Pump();
    ui.Find(UiSelector::Key("file-menu")).Tap();
    ui.Find(UiSelector::Text("Load code sample")).Tap();
    ui.Pump(400ms);
    ui.Pump();

    const auto close = ui.Find(UiSelector::Text("Request window close"));
    const auto cancel = ui.Find(UiSelector::Text("Cancel"));
    const auto discard = ui.Find(UiSelector::Text("Discard"));
    close.Tap();
    WaitForFixture(ui, [&] { return cancel.Exists(); });
    cancel.Tap();
    WaitForFixture(ui, [&] { return !cancel.Exists(); });
    Check(window_count() == 1, "Cancel keeps the window in the saved workspace");
    close.Tap();
    WaitForFixture(ui, [&] { return discard.Exists(); });
    discard.Tap();
    WaitForFixture(ui, [&] { return window_count() == 0; });
  }
}

void TapFileTreeAction(UiTest& ui, const UiSemanticQuery& action) {
  const auto viewport = ui.Find(UiSelector::Key("file-tree-viewport")).One().visible_bounds;
  const auto actions = action.All();
  Check(!actions.empty(), "The file tree action exists");
  const auto original = actions.front().bounds;
  const auto overflow = original.x + original.width - (viewport.x + viewport.width);
  if (overflow > 0.0F) {
    ui.SendScroll({.position = {viewport.x + viewport.width / 2.0F, original.y + original.height / 2.0F},
                   .delta_x = overflow});
    ui.Pump(300ms);
  }
  const auto visible = action.All().front().bounds.Intersection(viewport);
  Check(!visible.IsEmpty(), "The action can be reached in the file tree viewport");
  ui.TapAt({visible.x + visible.width / 2.0F, visible.y + visible.height / 2.0F});
}

void LibraryStorageFlow(const File& directory, const char* package_path) {
  using namespace folio;
  const auto attachments = directory.Child("source").Child("attachments");
  const auto source = *attachments.Parent();
  constexpr std::string_view image = "image bytes";
  Check(attachments.CreateDirectories() && attachments.Child("sample.png").WriteString(image),
        "Prepare the document's local attachment");
  const auto input = Codec(DocumentFormat::Markdown).Import("# Library article\n\n![Sample](attachments/sample.png)");
  Check(input.document.has_value(), "The source document imports in Strict mode");
  const auto encoded = Codec(DocumentFormat::Json).Export(*input.document);
  Check(encoded.text.has_value(), "The managed package uses the JSON codec");
  const auto root = directory.Child("library");
  bool written = false;
  const Application seed([] { return View{}; }, {.application_hooks = {[&](ApplicationContext&) {
    auto library = std::make_shared<DocumentLibrary>(root);
    UseApplicationTaskScope().Launch([&, library]() -> Task<void> {
      const auto package = *library->Package("library-doc");
      const std::vector sources{FileSource(source, FileType::Directory, false)};
      const auto result = co_await WriteLibraryPackage(package, *encoded.text, std::nullopt, sources, *input.document);
      Check(result.Succeeded(), "The first save copies the attachment into the managed package");
      const LibraryEntry parent{"project", "Project", "", true};
      const LibraryEntry nested{"archive", "Archive", "project", true};
      const LibraryEntry reserved{"reserved", "Reserved", "archive", true};
      const LibraryEntry initial{"library-doc", "Article", "", false};
      const LibraryEntry moved{"library-doc", "Planning", "archive", false};
      Check((co_await library->Put(parent)) == LibraryWriteResult::Saved, "The library creates a top-level folder");
      Check((co_await library->Put(nested)) == LibraryWriteResult::Saved, "The library creates a nested folder");
      const auto confirmed = library->Subtree(parent.id);
      Check((co_await library->Put(reserved)) == LibraryWriteResult::Saved, "The library creates a sibling name fixture");
      Check((co_await library->Remove(confirmed)) == LibraryWriteResult::Changed && library->Find(reserved.id),
            "Deletion refuses a confirmation that predates an added descendant");
      Check(!library->CanPlace("project", "archive"), "A folder cannot move into its own descendants");
      Check((co_await library->Put(initial)) == LibraryWriteResult::Saved &&
                (co_await library->Put(moved)) == LibraryWriteResult::Saved,
            "The same document ID can move and be renamed");
      WorkspaceStore workspace(directory);
      workspace.Set({.active_window = "workbench", .windows = {{.id = "workbench",
          .tabs = {{.id = 1, .name = "Article", .library_document = "library-doc"}}, .selected = 1,
          .library_expanded = {"", "project", "archive"}}}});
      written = true;
    });
  }}});
  {
    UiTest ui(seed);
    WaitForFixture(ui, [&] { return written; });
  }
  Check(source.DeleteRecursively(), "The original source and attachment can disappear after import");
  const auto package = root.Child("documents").Child("library-doc");
  Check(package.Child("attachments").Child("sample.png").ReadString().Value() == image &&
            Codec(DocumentFormat::Json).Import(package.Child("article.json").ReadString().Value()).document == input.document,
        "The original JSON and attachment survive folder moves and renaming");
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) { InstallFolioWithWorkspace(context, {}, directory); }},
      .window_hooks = {InstallWorkbench}});
  UiTest ui(app, {.viewport = {360, 640}, .resource_provider = std::make_shared<PackageResources>(package_path)});
  const auto editor = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
  WaitForFixtureWithMessage(ui, [&] { return editor.Exists() && editor.One().read_only == true; },
                            "The managed legacy article is read-only");
  Check(editor.One().value.starts_with("Library article") &&
             !ui.Find(UiSelector::Key("formatting")).Exists() &&
             !ui.FindSemantics(UiSemanticSelector::Identifier("toggle-reading-mode")).Exists() &&
            ui.FindSemantics(UiSemanticSelector::Label("Planning, switch document")).Exists(),
        "Restart restores the document by ID and resolves its current display name");
  const auto sidebar = ui.FindSemantics(UiSemanticSelector::Identifier("show-sidebar")).One().bounds;
  ui.TapAt({sidebar.x + sidebar.width / 2.0F, sidebar.y + sidebar.height / 2.0F});
  ui.Pump(400ms);
  Check(ui.FindSemantics(UiSemanticSelector::Label("Workspace")).Exists() &&
            !ui.FindSemantics(UiSemanticSelector::Label("My Documents")).Exists() &&
            ui.FindSemantics(UiSemanticSelector::Label("Archive")).Exists() &&
            ui.FindSemantics(UiSemanticSelector::Label("Planning")).Exists(),
        "The workspace root directly contains the previously saved folders and documents");
  TapFileTreeAction(ui, ui.FindSemantics(UiSemanticSelector::Label("Actions for Planning")));
  ui.Find(UiSelector::Text("Rename…")).Tap();
  const auto name_field = ui.Find(UiSelector::Key("library-entry-name"));
  const auto name_semantics = ui.FindSemantics(UiSemanticSelector::Identifier("library-entry-name"));
  name_field.Tap();
  name_field.ReplaceText("invalid/name");
  ui.PressKey(Key::Enter);
  Check(name_semantics.One().error == "Enter a valid name." && name_semantics.One().focused,
        "An invalid name keeps the dialog open and shows an inline error");
  name_field.ReplaceText("Reserved");
  ui.PressKey(Key::Enter);
  WaitForFixture(ui, [&] { return name_semantics.One().error.starts_with("A file or folder already uses that name."); });
  Check(name_semantics.One().value == "Reserved" && name_semantics.One().focused,
        "A duplicate name keeps the input and keyboard focus");
  name_field.ReplaceText("Product plan");
  Send(ui, {{.kind = TextInputCommandKind::UpdateComposition, .text = "jihua"}});
  ui.PressKey(Key::Enter);
  Check(name_field.Exists(), "Enter during IME composition keeps the rename dialog open");
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "计划"}});
  const auto blocked_staging = root.Child("catalog.json.tmp");
  Check(blocked_staging.CreateDirectories() && blocked_staging.Child("fixture").WriteString(""),
        "Block the catalog staging write for the rename fixture");
  ui.PressKey(Key::Enter);
  WaitForFixture(ui, [&] { return name_semantics.One().error.starts_with("Could not write the change"); });
  Check(name_semantics.One().value == "Product plan计划" && name_semantics.One().focused,
        "A storage write failure retains the attempted name and focus");
  Check(blocked_staging.DeleteRecursively(), "Allow the catalog staging write to be retried");
  ui.PressKey(Key::Enter);
  WaitForFixture(ui, [&] {
    return !name_field.Exists() && ui.FindSemantics(UiSemanticSelector::Label("Product plan计划")).Exists();
  });
  const auto renamed = nlohmann::json::parse(root.Child("catalog.json").ReadString().Value());
  Check(std::ranges::any_of(renamed.at("entries"), [](const auto& entry) {
    return entry.at("id") == "library-doc" && entry.at("parent") == "archive" && entry.at("name") == "Product plan计划";
  }), "Enter persists the committed name on the same document in the same folder");
  const auto bounds = ui.FindSemantics(UiSemanticSelector::Label("Archive")).One().bounds;
  const auto viewport = ui.Find(UiSelector::Key("file-tree-viewport")).One().visible_bounds;
  const auto visible = bounds.Intersection(viewport);
  const Point touch{visible.x + visible.width / 2.0F, visible.y + visible.height / 2.0F};
  ui.SendPointer({.type = PointerEventType::Down, .pointer_id = 7, .position = touch,
                  .device_kind = PointerDeviceKind::Touch, .changed_button = PointerButton::Primary,
                  .pressed_buttons = PointerButton::Primary});
  ui.Pump(800ms);
  ui.SendPointer({.type = PointerEventType::Up, .pointer_id = 7, .position = touch,
                  .device_kind = PointerDeviceKind::Touch, .changed_button = PointerButton::Primary});
  ui.Pump();
  Check(ui.Find(UiSelector::Text("New folder…")).Exists(), "Long pressing a library folder opens its actions on release");
  Check(ui.Find(UiSelector::Text("Import into this folder…")).Exists(), "Each workspace folder has a targeted import action");
  ui.Find(UiSelector::Text("New document")).Tap();
  ui.Pump(400ms);
#if defined(__APPLE__)
  ui.PressKey(Key::S, {.meta = true});
#else
  ui.PressKey(Key::S, {.control = true});
#endif
  WaitForFixture(ui, [&] {
    const auto record = nlohmann::json::parse(root.Child("catalog.json").ReadString().Value());
    return std::ranges::any_of(record.at("entries"), [](const auto& entry) {
      return !entry.at("folder").template get<bool>() && entry.at("id") != "library-doc" && entry.at("parent") == "archive";
    });
  });
}

void LibraryDeleteFlow(const File& directory, const char* package_path) {
  using namespace folio;
  using Json = nlohmann::json;
  const auto library = directory.Child("library");
  const auto catalog = library.Child("catalog.json");
  const auto documents = library.Child("documents");
  const auto external = directory.Child("External.md");
  const auto managed = documents.Child("article");
  const auto attachment = managed.Child("attachments").Child("sample.png");
  const auto orphan = documents.Child("already-deleted");
  const Json entries = Json::array({
      {{"id", "project"}, {"name", "Project"}, {"parent", ""}, {"folder", true}},
      {{"id", "nested"}, {"name", "Nested"}, {"parent", "project"}, {"folder", true}},
      {{"id", "article"}, {"name", "Article"}, {"parent", "nested"}, {"folder", false}},
      {{"id", "keep"}, {"name", "Keep"}, {"parent", ""}, {"folder", true}},
  });
  const auto encoded = Codec(DocumentFormat::Json).Export(StoreCode("# Managed body", "text"));
  Check(encoded.text && attachment.Parent()->CreateDirectories() && attachment.WriteString("image bytes") &&
            managed.Child("article.json").WriteString(*encoded.text) &&
            orphan.CreateDirectories() && orphan.Child("article.json").WriteString(*encoded.text) &&
            external.WriteString("# External body") &&
            catalog.WriteString(Json{{"version", 1}, {"entries", entries}, {"pending_deletions", {"already-deleted"}}}.dump()),
        "Write the workspace and a pending package cleanup from a previous launch");
  const WorkspaceLocation external_location{external.Path(), false};
  bool seed = true;
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        if (std::exchange(seed, false)) {
          store->Set({.active_window = "workbench", .windows = {{.id = "workbench",
              .tabs = {{.id = 1, .name = "Article", .library_document = "article"},
                       {.id = 2, .name = "External.md", .location = external_location},
                       {.id = 3, .name = "Stale", .library_document = "already-deleted"}},
              .selected = 1, .library_expanded = {"project", "nested", "keep"}}},
              .recent = {{"article", "Article", {}, RecentKind::File, "article"},
                         {"external", "External.md", external_location},
                         {"stale", "Stale", {}, RecentKind::File, "already-deleted"}}});
        }
        InstallFolioWithWorkspace(context, std::move(store), directory);
      }},
      .window_hooks = {InstallWorkbench}});
  const auto options = UiTestOptions{.viewport = {360, 640},
      .resource_provider = std::make_shared<PackageResources>(package_path)};
  {
    UiTest ui(app, options);
    const auto read_catalog = [&] { return Json::parse(catalog.ReadString().Value()); };
    const auto read_workspace = [&] { return Json::parse(directory.Child("workspace.json").ReadString().Value()); };
    const auto by_label = [&](std::string label) { return ui.FindSemantics(UiSemanticSelector::Label(std::move(label))); };
    const auto tap = [&](const UiSemanticQuery& target) {
      const auto bounds = target.One().bounds;
      ui.TapAt({bounds.x + bounds.width / 2, bounds.y + bounds.height / 2});
    };
    const auto editor = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
    WaitForFixture(ui, [&] { return editor.Exists() && !read_catalog().contains("pending_deletions"); });
    const auto restored = read_workspace();
    Check(!orphan.Stat().Succeeded() && restored.at("recent").size() == 2 &&
              restored.at("windows").front().at("tabs").size() == 2,
          "Restart removes stale deleted tabs and history and finishes queued package cleanup");
    tap(editor);
    Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = " Unsaved"}});
    tap(ui.FindSemantics(UiSemanticSelector::Identifier("show-sidebar")));
    ui.Pump(400ms);
    const auto delete_menu = ui.Find(UiSelector::Text("Delete…"));
    tap(by_label("Actions for External.md"));
    Check(ui.Find(UiSelector::Text("Remove from recently opened")).Exists() && !delete_menu.Exists(),
          "External history offers removal without a delete command");
    ui.PressKey(Key::Escape);
    const auto confirm = ui.Find(UiSelector::Text("Delete"));
    const auto article_actions = by_label("Actions for Article").All();
    Check(article_actions.size() == 2, "The managed article is present in the workspace and recent history");
    const auto article_bounds = article_actions.front().bounds;
    ui.TapAt({article_bounds.x + article_bounds.width / 2, article_bounds.y + article_bounds.height / 2});
    delete_menu.Tap();
    WaitForFixture(ui, [&] { return confirm.Exists(); });
    Check(ui.Find(UiSelector::Text("Delete “Article”?")).Exists() &&
              ui.Find(UiSelector::Text("This permanently deletes the document and its attachments\n\n"
                                       "Unsaved changes in open documents will also be discarded")).Exists(),
          "A single document confirmation names the document and warns about its attachment and unsaved changes");
    ui.PressKey(Key::Escape);
    WaitForFixture(ui, [&] { return !confirm.Exists(); });
    const auto open_delete = [&] {
      tap(by_label("Actions for Project"));
      delete_menu.Tap();
      WaitForFixture(ui, [&] { return confirm.Exists(); });
    };
    open_delete();
    const auto cancel = by_label("Cancel");
    Check(cancel.One().focused, "The destructive dialog initially focuses Cancel");
    Check(ui.Find(UiSelector::Text("This permanently deletes the folder and its contents, including attachments\n"
                                   "Documents: 1 · Subfolders: 1\n\n"
                                   "Unsaved changes in open documents will also be discarded\n• Article")).Exists(),
          "The confirmation counts descendants and names the document with unsaved changes");
    ui.PressKey(Key::Enter);
    WaitForFixture(ui, [&] { return !confirm.Exists(); });
    Check(read_catalog().at("entries") == entries && attachment.Stat().Succeeded(),
          "Activating the default Cancel leaves the catalog and attachments intact");

    const auto blocked = library.Child("catalog.json.tmp");
    Check(blocked.CreateDirectories() && blocked.Child("fixture").WriteString(""), "Block the catalog write");
    open_delete();
    confirm.Tap();
    const auto failure = ui.Find(UiSelector::Text("Could not delete"));
    WaitForFixture(ui, [&] { return failure.Exists(); });
    Check(attachment.Stat().Succeeded() && read_workspace().at("windows").front().at("tabs").size() == 2 &&
              read_catalog().at("entries") == entries,
          "A failed catalog write keeps the original file, workspace entry and tab");
    ui.Find(UiSelector::Text("Close")).Tap();
    WaitForFixture(ui, [&] { return !failure.Exists(); });
    Check(blocked.DeleteRecursively(), "Allow the catalog write to be retried");

    open_delete();
    confirm.Tap();
    WaitForFixture(ui, [&] { return !managed.Stat().Succeeded() && !read_catalog().contains("pending_deletions"); });
    const auto saved = read_workspace();
    const auto& window = saved.at("windows").front();
    const auto& recent = saved.at("recent");
    Check(read_catalog().at("entries") == Json::array({entries.back()}) && external.Stat().Succeeded(),
          "Confirming removes the subtree and its attachment while keeping unrelated entries and external files");
    Check(window.at("tabs").size() == 1 && window.at("selected") == 2 &&
              window.at("library_expanded") == Json::array({"keep"}) &&
              recent.size() == 1 && recent.front().at("id") == "external",
          "The workspace clears deleted tabs, history and expansion state and selects the surviving tab");
  }
  {
    UiTest ui(app, options);
    const auto editor = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
    WaitForFixture(ui, [&] { return editor.Exists(); });
    Check(editor.One().value == "# External body", "Restart opens the surviving tab");
  }
}

void ExternalHistoryFlow(const File& directory, const char* package_path) {
  using namespace folio;
  const auto project = directory.Child("Project");
  const auto document = project.Child("Notes.md");
  Check(project.CreateDirectories() && document.WriteString("# Notes\n\nAn external document."),
        "Create the external document fixture");
  const WorkspaceLocation folder_location{project.Path(), true};
  const WorkspaceLocation file_location{document.Path(), false};
  bool seed = true;
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        if (std::exchange(seed, false)) {
          store->Set({.active_window = "external", .windows = {{.id = "external",
              .folders = {{1, "Project", folder_location, "folder"}},
              .tabs = {{.id = 1, .name = "Notes.md", .location = file_location, .folder = 1,
                        .relative = {"Notes.md"}}}, .selected = 1}},
              .recent = {{"folder", "Project", folder_location, RecentKind::Folder},
                         {"file", "Notes.md", file_location}}});
        }
        InstallFolioWithWorkspace(context, std::move(store), directory);
      }},
      .window_hooks = {InstallWorkbench}});
  const auto options = UiTestOptions{.viewport = {360, 640},
      .resource_provider = std::make_shared<PackageResources>(package_path)};
  const auto tap = [](UiTest& ui, const SemanticNode& node) {
    const auto bounds = node.bounds;
    ui.TapAt({bounds.x + bounds.width / 2.0F, bounds.y + bounds.height / 2.0F});
  };
  for (const bool first_launch : {true, false}) {
    UiTest ui(app, options);
    const auto by_label = [&](std::string label) { return ui.FindSemantics(UiSemanticSelector::Label(std::move(label))); };
    const auto editor = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
    WaitForFixture(ui, [&] { return editor.Exists(); });
    if (first_launch) {
      Check(editor.One().value == "# Notes\n\nAn external document.", "The original external tab opens with its contents");
    } else {
      Check(ui.Find(UiSelector::Key("source-editor")).Exists() && editor.One().value == "{}\n",
            "The newly created source tab survives restart and stays selected");
    }
    tap(ui, ui.FindSemantics(UiSemanticSelector::Identifier("show-sidebar")).One());
    ui.Pump(400ms);
    const auto locations = by_label("External locations");
    Check(!locations.Exists() && by_label("Project").Count() == 1,
          "Previously mounted folders start in history and remain unmounted");
    if (!first_launch) {
      Check(!by_label("Notes.md").Exists(), "An explicitly removed recent entry stays removed on restart");
      continue;
    }
    by_label("Project").PerformSemanticAction({SemanticActionKind::Activate, {}});
    WaitForFixtureWithMessage(ui, [&] { return locations.Exists() && by_label("Project").Count() >= 2; },
                              "Activating a recent folder remounts it under External locations");
    TapFileTreeAction(ui, by_label("Actions for Project"));
    ui.Find(UiSelector::Text("New folder…")).Tap();
    const auto external_name = ui.Find(UiSelector::Key("name"));
    external_name.Tap();
    external_name.ReplaceText("Created with Enter");
    ui.PressKey(Key::Enter);
    WaitForFixture(ui, [&] { return !external_name.Exists() && project.Child("Created with Enter").IsDirectory(); });
    TapFileTreeAction(ui, by_label("Actions for Project"));
    ui.Find(UiSelector::Text("New file…")).Tap();
    external_name.Tap();
    external_name.ReplaceText("Created.json");
    ui.PressKey(Key::Enter);
    WaitForFixtureWithMessage(ui, [&] { return !external_name.Exists() && project.Child("Created.json").IsFile(); },
                              "A writable mount can create a file without another picker");
    // Creating a file opens its tab and closes the compact sidebar.
    WaitForFixtureWithMessage(ui, [&] { return editor.Exists() && editor.One().value == "{}\n"; },
                              "New JSON opens as an ordinary JSON object in the source editor");
    Check(project.Child("Created.json").ReadString().Value() == "{}\n", "New JSON has no private schema");
    ui.Pump(400ms);
    tap(ui, ui.FindSemantics(UiSemanticSelector::Identifier("show-sidebar")).One());
    ui.Pump(400ms);
    TapFileTreeAction(ui, by_label("Actions for Project"));
    ui.Find(UiSelector::Text("Remove from external locations")).Tap();
    WaitForFixtureWithMessage(ui, [&] { return !locations.Exists(); }, "Unmounting hides external locations");
    Check(by_label("Project").Count() == 1, "Unmounting the folder preserves its recent entry");
    tap(ui, by_label("Actions for Notes.md").One());
    ui.Find(UiSelector::Text("Remove from recently opened")).Tap();
    WaitForFixture(ui, [&] { return !by_label("Notes.md").Exists(); });
    tap(ui, ui.FindSemantics(UiSemanticSelector::Identifier("hide-sidebar")).One());
    ui.Pump(400ms);
    Check(editor.Exists() && document.ReadString().Succeeded(), "Removing a recent item preserves the tab and file");
  }
}

void FileTreeHorizontalScroll(const File& directory, const char* package_path) {
  using namespace folio;
  const std::string filename = "a-long-file-name-at-the-end-of-the-expanded-directory-tree.cpp";
  bool written = false;
  const Application setup([] { return View{}; }, {.application_hooks = {[&](ApplicationContext&) {
    auto library = std::make_shared<DocumentLibrary>(directory.Child("library"));
    UseApplicationTaskScope().Launch([&, library]() -> Task<void> {
      std::vector<std::string> expanded;
      std::string parent;
      for (int depth = 0; depth < 12; ++depth) {
        const auto id = "level-" + std::to_string(depth);
        Check((co_await library->Put({id, id, parent, true})) == LibraryWriteResult::Saved,
              "Save a deeply nested folder");
        expanded.push_back(id);
        parent = id;
      }
      Check((co_await library->Put({"nested-source", filename, parent, false})) == LibraryWriteResult::Saved,
            "Save the deep file entry");
      WorkspaceStore store(directory);
      store.Set({.active_window = "deep-tree", .windows = {{.id = "deep-tree", .library_expanded = expanded}}});
      written = true;
    });
  }}});
  {
    UiTest ui(setup);
    WaitForFixtureWithMessage(ui, [&] { return written; }, "The deep tree fixture is saved");
  }
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) { InstallFolioWithWorkspace(context, {}, directory); }},
      .window_hooks = {InstallWorkbench}});
  const auto tree_key = UiSelector::Key("file-tree-viewport");
  for (const auto size : {Size{360, 940}, Size{880, 820}}) {
    UiTest ui(app, {.viewport = size, .resource_provider = std::make_shared<PackageResources>(package_path)});
    const auto viewport = ui.Find(tree_key);
    const auto sidebar = ui.FindSemantics(UiSemanticSelector::Identifier("show-sidebar"));
    if (sidebar.Exists()) {
      sidebar.PerformSemanticAction({SemanticActionKind::Activate, {}});
    }
    ui.Pump(400ms);
    const auto bounds = viewport.One().visible_bounds;
    const auto leaf = viewport.Find(UiSelector::Key("library-nested-source"));
    const auto before = leaf.One().bounds;
    const auto right = bounds.x + bounds.width;
    Check(before.x + before.width > right, "The deep row extends horizontally beyond the sidebar");
    const Point position{bounds.x + bounds.width / 2.0F, bounds.y + bounds.height / 2.0F};
    const auto moved = ui.SendScroll({.position = position, .delta_y = 1000.0F, .modifiers = {.shift = true}});
    ui.Pump(400ms);
    const auto revealed = leaf.One();
    Check(revealed.bounds.x < before.x && moved.y > 0.0F &&
              !revealed.bounds.Intersection(bounds).IsEmpty(),
          ("Horizontal scrolling reveals the deep file row. Viewport " + std::to_string(bounds.x) + "," +
           std::to_string(bounds.y) + " " + std::to_string(bounds.width) + "x" + std::to_string(bounds.height) +
           ", row " + std::to_string(revealed.bounds.x) + "," + std::to_string(revealed.bounds.y) + " " +
           std::to_string(revealed.bounds.width) + "x" + std::to_string(revealed.bounds.height) +
           ", wheel " + std::to_string(moved.y)).c_str());
    Check(revealed.bounds.x + revealed.bounds.width <= right + 1.0F, "The end of the deep row scrolls into view");
    const auto action = ui.FindSemantics(UiSemanticSelector::Label("Actions for " + filename));
    if (action.Exists()) {
      const auto button = action.One().bounds;
      const Point center{button.x + button.width / 2.0F, button.y + button.height / 2.0F};
      Check(bounds.Contains(center), "The deep file's action button scrolls into the sidebar");
      ui.TapAt(center);
      Check(ui.Find(UiSelector::Text("Rename…")).Exists(), "The horizontal viewport forwards taps to scrolled rows");
    }
  }
}

void SourceEditorFlow(const char* package_path) {
  const auto& codec = folio::Codec(folio::DocumentFormat::Source);
  Check(folio::FormatOf("sample.CPP") == folio::DocumentFormat::Source &&
            folio::SourceLanguageFor("sample.CPP") == "cpp", "C++ files are recognized regardless of case");
  const auto snapshot = folio::StoreCode("  // 示例\r\n\treturn 0;\r\n", "cpp");
  const auto json = folio::Codec(folio::DocumentFormat::Json).Export(snapshot);
  Check(json.text.has_value(), "Source tabs can be saved in the workspace");
  const auto reopened = folio::Codec(folio::DocumentFormat::Json).Import(*json.text);
  Check(reopened.document == snapshot && codec.Export(*reopened.document).text == "  // 示例\n\treturn 0;\n",
        "Reopening a source tab preserves indentation, Unicode, and the final newline");

  const Application app(App, {.show_debug_overlay = false, .application_hooks = {folio::InstallFolio},
                              .window_hooks = {folio::InstallWorkbench}});
  UiTest ui(app, {.viewport = {880, 640}, .resource_provider = std::make_shared<PackageResources>(package_path)});
#if defined(__APPLE__)
  const KeyModifiers primary{.meta = true};
#else
  const KeyModifiers primary{.control = true};
#endif
  ui.PressKey(Key::N, primary);
  const auto editor = ui.Find(UiSelector::Key("source-editor"));
  WaitForFixture(ui, [&] { return editor.Exists(); });
  editor.Tap();
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "int x;\n// 示例"}});
  const auto article = ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
  if (article.One().value != "int x;\n// 示例") {
    throw std::runtime_error("Unexpected source editor value [" + article.One().value + "]");
  }
  ui.PressKey(Key::Z, primary);
  ui.Pump();
  Check(article.One().value.empty(), "Undo retains the source editor's editing history");
  ui.Find(UiSelector::Key("file-menu")).Tap();
  Check(!ui.Find(UiSelector::Text("New rich document")).Exists() && !ui.Find(UiSelector::Text("Load sample")).Exists(),
        "The file menu offers source creation and a code sample");
  ui.Find(UiSelector::Text("Load code sample")).Tap();
  WaitForFixture(ui, [&] {
    return ui.FindSemantics(UiSemanticSelector::Identifier("article-editor")).One().value.find("int main()") !=
        std::string::npos;
  });
}

void FindReplaceFlow(const char* package_path, Size viewport) {
  const Application app(App, {.show_debug_overlay = false, .application_hooks = {folio::InstallFolio},
                              .window_hooks = {folio::InstallWorkbench}});
  UiTest ui(app, {.viewport = viewport, .resource_provider = std::make_shared<PackageResources>(package_path)});
#if defined(__APPLE__)
  const KeyModifiers primary{.meta = true};
#else
  const KeyModifiers primary{.control = true};
#endif
  const auto by_id = [&](const char* id) { return ui.FindSemantics(UiSemanticSelector::Identifier(id)); };
  const auto by_label = [&](const char* label) { return ui.FindSemantics(UiSemanticSelector::Label(label)); };
  const auto tap = [&](const UiSemanticQuery& target) {
    const auto bounds = target.One().bounds;
    ui.TapAt({bounds.x + bounds.width / 2.0F, bounds.y + bounds.height / 2.0F});
  };
  ui.PressKey(Key::N, primary);
  const auto editor = ui.Find(UiSelector::Key("source-editor"));
  WaitForFixture(ui, [&] { return editor.Exists(); });
  const auto article = by_id("article-editor");
  const auto find = by_id("find-query");
  const auto replace = by_id("replace-text");
  const auto single = by_label("Replace");
  const auto all = by_label("Replace all");
  const auto count = by_id("find-count");
  const auto previous = by_label("Previous match");
  const auto next = by_label("Next match");
  editor.Tap();
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "词 词 🙂\n词"}});
  ui.PressKey(Key::R, primary);
  WaitForFixture(ui, [&] { return find.Exists() && find.One().focused && replace.Exists(); });
  Check(!replace.One().offscreen && replace.One().bounds.width >= 100.0F,
        "The replacement field has enough visible width to enter text");
  Check(!replace.One().focused, "The platform shortcut expands Replace and focuses the Find field");
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "词"}});
  WaitForFixture(ui, [&] { return all.One().enabled; });
  tap(previous);
  Check(count.One().label == "Match 3 of 3", "Previous match wraps to the final result");
  tap(next);
  Check(count.One().label == "Match 1 of 3", "Next match wraps to the first result");
  if (viewport.width == 360.0F) {
    const auto query_bounds = find.One().bounds;
    const auto count_bounds = count.One().bounds;
    const auto previous_bounds = previous.One().bounds;
    const auto next_bounds = next.One().bounds;
    Check(query_bounds.width >= 180.0F && count_bounds.y >= query_bounds.y &&
              count_bounds.y + count_bounds.height <= query_bounds.y + query_bounds.height &&
              previous_bounds.y == query_bounds.y && next_bounds.y == query_bounds.y &&
              previous_bounds.width <= 32.0F && next_bounds.width <= 32.0F,
          "On a narrow viewport, the match count and navigation share the query row and leave room for text");
  }
  tap(replace);
  Send(ui, {{.kind = TextInputCommandKind::UpdateComposition, .text = "ci"}});
  Check(!single.One().enabled && !all.One().enabled, "Replacement is unavailable during IME preedit");
  ui.PressKey(Key::Enter);
  Check(article.One().value == "词 词 🙂\n词", "Enter while composing does not modify the document");
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "词词"}});
  WaitForFixture(ui, [&] { return all.One().enabled; });
  ui.PressKey(Key::Enter);
  Check(article.One().value == "词 词 🙂\n词", "Enter in the replacement field does not apply an edit");
  tap(single);
  WaitForFixture(ui, [&] { return article.One().value == "词词 词 🙂\n词"; });
  Check(article.One().value == "词词 词 🙂\n词", "Replacing one match advances past its newly inserted matches");
  tap(all);
  WaitForFixture(ui, [&] { return article.One().value == "词词词词 词词 🙂\n词词" && all.One().enabled; });
  tap(replace);
  Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "新"}});
  ui.PressKey(Key::Z, primary);
  Check(replace.One().value == "词词" && article.One().value == "词词词词 词词 🙂\n词词",
        "Undo in the replacement field leaves the editor's batch history alone");
  tap(by_label("Close find"));
  editor.Tap();
  ui.PressKey(Key::Z, primary);
  Check(article.One().value == "词词 词 🙂\n词", "One Undo reverts Replace all while keeping the earlier replacement");
  auto shifted = primary;
  shifted.shift = true;
  ui.PressKey(Key::Z, shifted);
  Check(article.One().value == "词词词词 词词 🙂\n词词", "One Redo reapplies all replacements");

  ui.PressKey(Key::F, primary);
  WaitForFixture(ui, [&] { return find.Exists() && find.One().focused; });
  if (replace.Exists()) {
    tap(by_id("toggle-replace"));
  }
  Check(!replace.Exists(), "The replacement controls can be collapsed");
  tap(by_id("toggle-replace"));
  Check(replace.Exists() && !replace.One().focused, "Expanding Replace does not focus the replacement field");
  tap(replace);
  ui.PressKey(Key::A, primary);
  ui.PressKey(Key::Backspace);
  WaitForFixture(ui, [&] { return all.One().enabled && replace.One().value.empty(); });
  tap(all);
  Check(article.One().value == "  🙂\n", "An empty replacement removes the matches");
}

void PaletteFlow(const char* package_path) {
  const Application app(App, {
      .show_debug_overlay = false,
      .application_hooks = {folio::InstallFolio},
      .window_hooks = {folio::InstallWorkbench},
  });
  UiTest ui(app, {.viewport = {880, 640}, .resource_provider = std::make_shared<PackageResources>(package_path)});
#if defined(__APPLE__)
  const KeyModifiers primary{.meta = true};
#else
  const KeyModifiers primary{.control = true};
#endif
  auto shifted = primary;
  shifted.shift = true;
  const auto palette = ui.Find(UiSelector::Key("command-palette"));
  const auto query = ui.Find(UiSelector::Key("palette-query"));
  const auto by_id = [&](const char* id) { return ui.FindSemantics(UiSemanticSelector::Identifier(id)); };
  const auto wait_for_close = [&] {
    ui.PumpUntil([&] { return !palette.Exists(); });
    ui.Pump();
  };
  const auto open = [&] {
    ui.PressKey(Key::P, shifted);
    ui.PumpUntil([&] { return by_id("palette-query").Exists() && by_id("palette-query").One().focused; });
  };
  const auto tap_semantic = [&](const UiSemanticQuery& node) {
    const auto rect = node.One().bounds;
    ui.TapAt({rect.x + rect.width / 2.0F, rect.y + rect.height / 2.0F});
  };

  ui.PressKey(Key::N, primary);
  const auto source = ui.Find(UiSelector::Key("source-editor"));
  WaitForFixture(ui, [&] { return source.Exists(); });
  open();
  const auto search_bounds = by_id("palette-query").One().bounds;
  const auto close_bounds = by_id("palette-close").One().bounds;
  Check(std::abs(search_bounds.height - close_bounds.height) < 0.5F &&
            std::abs(close_bounds.width - close_bounds.height) < 0.5F &&
            std::abs(search_bounds.y - close_bounds.y) < 0.5F,
        "The palette search field aligns with the square dismiss button");
  query.EnterText("bold");
  Check(!by_id("palette-editor.bold").Exists(), "Formatting commands are absent even when searched explicitly");
  query.ReplaceText("find");
  const auto find = by_id("palette-folio.find");
  Check(find.Exists() && find.One().enabled, "Source editing has a searchable Find command");
  tap_semantic(find);
  wait_for_close();
  WaitForFixture(ui, [&] { return by_id("find-query").Exists(); });
  open();
  ui.PressKey(Key::Escape);
  wait_for_close();
}

void ReadingPositionFlow(const File& directory, const char* package_path) {
  using namespace folio;
  const auto package = directory.Child("Legacy");
  const auto first = package.Child("article.md");
  const auto fixture = [](std::string_view name) {
    std::string text;
    for (int i = 0; i < 100; ++i) {
      if (i % 10 == 0) {
        text += "## Section " + std::to_string(i) + "\n\n";
      }
      text += std::string(name) + " 段落 " + std::to_string(i) + "\n\n";
    }
    return text;
  };
  const std::string first_body = fixture("First");
  Check(package.CreateDirectories() && first.WriteString(first_body),
        "Write long documents for reading position restoration");
  bool seed = true;
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        if (std::exchange(seed, false)) {
          store->Set({.active_window = "reading", .windows = {{.id = "reading",
              .tabs = {{.id = 1, .name = first.Name(), .location = {first.Path(), false},
                        .attachments = {package.Path(), false}}},
              .selected = 1, .sidebar_visible = false, .showing_outline = true}},
              .recent = {{"legacy", package.Name(), {package.Path(), false}, RecentKind::Package}}});
        }
        InstallFolioWithWorkspace(context, std::move(store), directory);
      }},
      .window_hooks = {InstallWorkbench}});

  const auto options = UiTestOptions{.viewport = {420, 640},
      .resource_provider = std::make_shared<PackageResources>(package_path)};
  const auto reading = [&](std::size_t tab) -> std::optional<ReadingPosition> {
    const auto json = nlohmann::json::parse(directory.Child("workspace.json").ReadString().Value());
    const auto& position = json["windows"][0]["tabs"][tab]["reading_position"];
    return position.is_object() ? std::optional(ReadingPosition{position["block_index"].get<std::uint64_t>(),
        position["text_fingerprint"].get<std::uint64_t>()}) : std::nullopt;
  };
  const auto wait_for_saved_position = [](UiTest& ui, const std::function<bool()>& saved) {
    // Auto-save starts after the frame that captures the new reading position.
    ui.PumpUntil(saved, {.timeout = 2s, .step = 32ms});
  };
  const auto article_for = [](UiTest& ui) {
    return ui.FindSemantics(UiSemanticSelector::Identifier("article-editor"));
  };
  const auto scroll_for = [&](UiTest& ui) { return article_for(ui).Find(UiSemanticSelector::Role(SemanticRole::ScrollView)); };
  const auto scroll_by = [](UiTest& ui, float delta) {
    const auto scroller = ui.Find(UiSelector::AllOf(UiSelector::Key("editor"), UiSelector::Enabled(true)));
    (void)scroller.ScrollBy({0.0F, delta});
    ui.Pump(32ms);
  };
  const auto wait_for_first = [&](UiTest& ui) {
    const auto restoring = ui.FindSemantics(UiSemanticSelector::Label("Restoring document…"));
    const auto article = article_for(ui);
    WaitForFixtureWithMessage(ui, [&] { return article.Exists() && !restoring.Exists(); }, "The reading workspace opens");
  };

  {
    UiTest ui(app, options);
    wait_for_first(ui);
    const auto article = article_for(ui);
    WaitForFixtureWithMessage(ui, [&] { return article.One().read_only == true; }, "The legacy package reader is read-only");
    if (!article.One().value.starts_with("Section 0")) {
      throw std::runtime_error("Unexpected legacy package start: " + article.One().value.substr(0, 80));
    }
    ui.UpdateWindowLifecycleState(WindowLifecycleState::Active);
    ui.Pump();
    scroll_by(ui, 1300);
    const auto scroll = scroll_for(ui);
    const auto first_offset = scroll.One().scroll->offset;
    Check(first_offset > 800, "The first tab has scrolled into its document");
    wait_for_saved_position(ui, [&] { return reading(0).has_value(); });
    Check(!ui.ActiveTextInput(), "Reading and tab switching do not start a text-input session");
  }
  const auto saved_first = reading(0);
  Check(saved_first.has_value(), "The package has a saved reading position");
  const std::string prefix = "A new paragraph\n\nAnother new paragraph\n\n";
  Check(first.WriteString(prefix + first_body), "Insert text before the saved position while the app is closed");

  {
    UiTest ui(app, options);
    wait_for_first(ui);
    const auto scroll = scroll_for(ui);
    WaitForFixtureWithMessage(ui, [&] { return scroll.One().scroll->offset > 800; },
                              "Reopening restores the active tab near its previous paragraph");
    wait_for_saved_position(ui, [&] {
      const auto current = reading(0);
      return current && current->block_index == saved_first->block_index + 2 &&
          current->text_fingerprint == saved_first->text_fingerprint;
    });
    Check(!ui.ActiveTextInput(), "Restoring a reading position leaves the editor unfocused");
  }
}

void ReadingModeFlow(const File& directory, const char* package_path) {
  using namespace folio;
  const auto document = directory.Child("Reading.md");
  Check(directory.CreateDirectories() && document.WriteString("# Title\n\n中文 [link](#title)\n\n- [ ] Task\n"),
        "Write the reading mode document");
  bool seed = true;
  const Application app(App, {.show_debug_overlay = false,
      .application_hooks = {[&](ApplicationContext& context) {
        auto store = std::make_shared<WorkspaceStore>(directory);
        if (std::exchange(seed, false)) {
          store->Set({.active_window = "mode", .windows = {{.id = "mode",
              .tabs = {{.id = 1, .name = document.Name(), .location = {document.Path(), false}}},
              .selected = 1, .sidebar_visible = false}}});
        }
        InstallFolioWithWorkspace(context, std::move(store), directory);
      }},
      .window_hooks = {InstallWorkbench}});
  auto options = UiTestOptions{.viewport = {920, 640},
      .resource_provider = std::make_shared<PackageResources>(package_path)};
  const auto by_id = [](UiTest& ui, const char* id) { return ui.FindSemantics(UiSemanticSelector::Identifier(id)); };
  const auto tap_mode = [&](UiTest& ui, PointerDeviceKind device) {
    const auto bounds = by_id(ui, "toggle-reading-mode").One().bounds;
    ui.TapAt({bounds.x + bounds.width / 2, bounds.y + bounds.height / 2}, {.device_kind = device});
  };
  {
    UiTest ui(app, options);
    const auto article = by_id(ui, "article-editor");
    const auto mode = by_id(ui, "toggle-reading-mode");
    WaitForFixtureWithMessage(ui, [&] { return article.Exists() && mode.Exists() && mode.One().enabled; },
                              "The reading mode switch is available");
    Check(mode.One().state_description == "Editing" && mode.One().label == "Switch to reading mode",
          "A wide title bar shows the editing icon with an accessible switch action");
    const auto committed = article.One().value;
    Check(committed.starts_with("# Title\n\n"), "Markdown opens with its source delimiters");
    tap_mode(ui, PointerDeviceKind::Mouse);
    Check(article.One().value == committed,
          "Reading mode keeps Markdown source read-only");
    Check(mode.One().state_description == "Reading" && mode.One().label == "Switch to editing mode" &&
              !ui.Find(UiSelector::Key("formatting")).Exists(),
          "Reading mode is visible and hides the formatting controls");
    ui.FindSemantics(UiSemanticSelector::Label("Find in document")).PerformSemanticAction({SemanticActionKind::Activate, {}});
    const auto query = by_id(ui, "find-query");
    WaitForFixtureWithMessage(ui, [&] { return query.Exists(); }, "The find bar is shown in reading mode");
    query.PerformSemanticAction({SemanticActionKind::Focus, {}});
    Send(ui, {{.kind = TextInputCommandKind::CommitText, .text = "中文"}});
    const auto next = ui.FindSemantics(UiSemanticSelector::Label("Next match"));
    WaitForFixtureWithMessage(ui, [&] { return next.Exists() && next.One().enabled; },
                              "Reading mode finds the committed Chinese text");
    Check(!by_id(ui, "toggle-replace").Exists() && !by_id(ui, "replace-text").Exists(),
          "Reading mode keeps search and hides replacement controls");
    next.PerformSemanticAction({SemanticActionKind::Activate, {}});
    Check(article.One().value == committed, "Navigating a match does not edit the document");
  }
  options.viewport = {420, 640};
  {
    UiTest ui(app, options);
    const auto article = by_id(ui, "article-editor");
    const auto mode = by_id(ui, "toggle-reading-mode");
    WaitForFixtureWithMessage(ui, [&] { return article.Exists() && mode.Exists() && mode.One().enabled; },
                              "The restored reading tab has a mode switch");
    Check(mode.One().state_description == "Reading" &&
              !ui.ActiveTextInput(),
          "Reading mode persists and uses the same icon control in a compact title bar");
    tap_mode(ui, PointerDeviceKind::Touch);
    Check(mode.One().state_description == "Editing" && ui.Find(UiSelector::Key("source-editor")).Exists(),
          "Switching back restores source editing");
    ui.Find(UiSelector::Key("source-editor")).Tap();
    Check(ui.ActiveTextInput().has_value(), "A tap on the document starts input in edit mode");
  }
}

} // namespace

int main(int argc, char** argv) {
  const auto directory = File(std::filesystem::temp_directory_path().u8string()).Child(folio::UniqueName("workspace-test-"));
  try {
    Check(argc == 2, "The Folio resource package path is required");
    WebUrls();
    DesktopDropTargets();
    DesktopDropCopies(directory.Child("desktop-drop"));
    FileOpenRouting(directory.Child("file-open"));
    DocumentLinks();
    ClipboardAttachmentFlow(directory.Child("clipboard"));
    {
      const Application storage([] { return View{}; }, {
          .application_hooks = {[&](ApplicationContext&) { WorkspaceStorage(directory.Child("store")); }},
      });
      UiTest ui(storage);
    }
    LocaleKeepsEditorMounted(directory.Child("locale"), argv[1]);
    WorkspaceRestoreFlow(directory.Child("flow"), argv[1]);
    ReadingPositionFlow(directory.Child("reading-flow"), argv[1]);
    ReadingModeFlow(directory.Child("mode-flow"), argv[1]);
    LibraryStorageFlow(directory.Child("library-flow"), argv[1]);
    LibraryDeleteFlow(directory.Child("library-delete"), argv[1]);
    ExternalHistoryFlow(directory.Child("external-history"), argv[1]);
    FileTreeHorizontalScroll(directory.Child("deep-tree"), argv[1]);
    SourceEditorFlow(argv[1]);
    FindReplaceFlow(argv[1], {360, 640});
    FindReplaceFlow(argv[1], {880, 640});
    PaletteFlow(argv[1]);
  } catch (const std::exception& error) {
    (void)directory.DeleteRecursively();
    std::cerr << error.what() << '\n';
    return 1;
  }
  (void)directory.DeleteRecursively();
}
