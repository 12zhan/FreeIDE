# FreeIDE

FreeIDE is a source and plain-text editor built with Lib-CodeEditor and HuxerUI. [Lib-RichEditor](../../README.md) provides compatibility with existing document packages.

**New document** opens a plain-text editor with line numbers, undo/redo, and find/replace. **Load code sample** opens a C++ example. External Markdown and JSON files open as source. Use **Open document package…** to view existing formatted documents read-only.

## Code editor settings

The code editor defaults to the bundled Maple Mono font from the Lib-CodeEditor preview. In **Settings → Editor**, select **Maple Mono (built in)** or **Use system monospace**, or enter the name of an installed font family and select **Apply**. The code editor and font preview use the same setting. Maple Mono is distributed under the [SIL Open Font License 1.1](resources/raw/fonts/MapleMono-LICENSE.txt).

In **Settings → Syntax rules**, choose **Load template**, edit the SweetLine JSON, and select **Install rule**. You can also choose **Import JSON…** to install a standalone grammar from disk. Set `name`, `fileSuffixes`, and `states.default`. For example, the template includes the `.demo` extension and highlights `let`, `print`, and `#` comments. Rules with the same name replace the installed version. The most recently installed rule for an extension takes precedence. Installed rules and the font preference persist across launches.

## Build and run

The `FreeIDE` CMake target in this directory builds the app with HuxerUI 0.5.5. Run `git submodule update --init --recursive` from the FreeIDE repository root to initialize the pinned Lib-CodeEditor dependency. The math renderer is enabled by default and requires Cargo and Rust. For native builds, run `rustup target add` with every target selected for the build.

| Preview target | Rust target |
| --- | --- |
| Windows x64 | `x86_64-pc-windows-msvc` |
| Android arm64-v8a / x86_64 | `aarch64-linux-android` / `x86_64-linux-android` |
| macOS arm64 / x86_64 | `aarch64-apple-darwin` / `x86_64-apple-darwin` |
| iOS arm64 device | `aarch64-apple-ios` |
| iOS arm64 / x86_64 simulator | `aarch64-apple-ios-sim` / `x86_64-apple-ios` |
| Linux arm64 / x86_64 | `aarch64-unknown-linux-gnu` / `x86_64-unknown-linux-gnu` |
| Web | `wasm32-unknown-emscripten` |

For Web, run `rustup toolchain install nightly --profile minimal --component rust-src`. The build compiles Rust's standard library with HuxerUI's Emscripten toolchain.

For source-only formulas, configure CMake with `-DFOLIO_BUILD_MATH_RENDERER=OFF`. On Android, pass `-PfolioBuildMathRenderer=OFF` to Gradle. On iOS, set `FOLIO_BUILD_MATH_RENDERER = OFF` in `platform/ios/Config/Local.xcconfig`.

Run these commands from this directory. The Android example selects Java 17 on macOS.

```sh
huxerui run macos --config debug
huxerui run android --config debug --abi arm64-v8a --java-home "$(/usr/libexec/java_home -v 17)"
```

### Build from a separate app directory

Copy this directory as the app source root, keeping its platform directories, resources, and plugin SDK sources together. Include the repository's [LICENSE](<../../LICENSE>) and [THIRD_PARTY_NOTICES](<../../THIRD_PARTY_NOTICES>) at the new app root for Linux DEB/RPM packages.

| Dependency | Default in this repository | Use a local checkout | Fetch the pinned source |
| --- | --- | --- | --- |
| Lib-RichEditor | Repository root | `FOLIO_RICHEDITOR_SOURCE_DIR` | `FOLIO_FETCH_RICHEDITOR=ON` |
| Lib-CodeEditor | `third_party/Lib-CodeEditor` submodule | `FOLIO_CODEEDITOR_SOURCE_DIR` | `FOLIO_FETCH_CODEEDITOR=ON` |

Choose each dependency independently using CMake cache options (`-D`) or the corresponding environment variables. A nonempty CMake cache value takes precedence over the environment variable of the same name. An explicit checkout takes precedence over fetching. Use absolute paths for external checkouts and initialize Lib-CodeEditor's submodules recursively. The pinned fetch initializes the required SweetEditor and SweetLine submodules automatically.

For example, configure and build the extracted app on Linux with both pins and an installed HuxerUI SDK. Use the SDK's supported compiler and Linux system development dependencies, including GTK 4.14 or later.

```sh
CC=clang-19 CXX=clang++-19 cmake -S /path/to/freeide-app -B /path/to/build -G Ninja \
  -DHUXERUI_HOME=/path/to/huxerui-sdk \
  -DFOLIO_FETCH_RICHEDITOR=ON -DFOLIO_FETCH_CODEEDITOR=ON \
  -DFOLIO_BUILD_MATH_RENDERER=OFF
cmake --build /path/to/build --target FreeIDE
```

When using `huxerui` to build or package, export the same values in the invoking shell so library graph discovery and the native build use the same editor choices. Start with clean build directories if they contain different explicit CMake overrides. This applies to Android's Gradle build and iOS's Xcode build. For example, run this from the extracted app root with the Android SDK and NDK configured.

```sh
FOLIO_FETCH_RICHEDITOR=ON FOLIO_FETCH_CODEEDITOR=ON \
  ORG_GRADLE_PROJECT_folioBuildMathRenderer=OFF \
  huxerui build android --sdk "$HUXERUI_HOME" --abi arm64-v8a --config release
```

The Lib-CodeEditor fetch uses upstream commit `4e67fd0c33a927f49727f22b90b02862ddd7d3ab`, matching the repository's submodule. The Lib-RichEditor fetch temporarily uses the compatible sources in FreeIDE commit `0da85d53117bca2f12f43399e41225c0706a21af`. Upstream Lib-RichEditor at `3fab32d` lacks FreeIDE's custom syntax API and Windows SweetLine profile fix. Move both changes upstream before switching to a verified upstream Lib-RichEditor pin.

## Desktop command line

Invoke the FreeIDE executable from your terminal. On macOS, use the executable inside the app bundle (`FreeIDE.app/Contents/MacOS/FreeIDE`). On Windows, FreeIDE is a GUI executable. Use `Start-Process -Wait -NoNewWindow` in PowerShell or `start "" /wait` at an interactive `cmd.exe` prompt when you need to wait for completion.

```sh
FreeIDE help
FreeIDE --lang zh help
FreeIDE version
FreeIDE agent
FreeIDE convert notes.md notes.json
FreeIDE convert notes.json -
```

`convert` accepts RichEditor JSON (`.json`) and Markdown (`.md` or `.markdown`). You can name a file with one of those extensions or write the opposite format to stdout with `-`. Use `--lossy` to allow unsupported formatting to be dropped with diagnostics on stderr. Use `--` before a filename that starts with `-`. Conversion supports FreeIDE formulas and inline image references. Keep attachment files reachable from the converted document if it uses relative references.

On Windows builds with PluginKit, `plugin list` shows installed plugins and `plugin browse` prints the [Free-IDE GitHub organization](https://github.com/Free-IDE). Download a Windows `.fpk` from a plugin repository's Releases page. Run `plugin install <file.fpk> --yes` to install it or `plugin update <file.fpk> --yes` to stage a different version of an installed plugin with the same ID. `--yes` explicitly authorizes installing or updating native code. Use packages from sources you trust. Close the FreeIDE GUI before running `list`, `install`, or `update` so the CLI can open the same plugin profile. Launch the GUI again to apply a staged update.

The CLI returns `0` on success, `1` on operation failure, and `2` on invalid usage.

## Native plugins

FreeIDE supports in-process file handlers, icon themes, and side panels on Windows and Android. Use CMake 3.24 or later. Build the `FreeIDE-plugin-sdk` target to publish the headers and ABI stamp for your platform. Android plugin builds also use the shared runtime published by that target and `ANDROID_STL=c++_shared`. See the [standalone `.note` example](plugins/note/README.md) for a Windows file handler.

Open **File actions → Plugins → Install plugin…** and select a `.fpk` file. FreeIDE reads the package manifest to show the plugin ID, version, platform, and extensions. Approve the package to start extraction and installation. The Plugins page shows the progress and the latest installation log.

Package the generated directory with `python3 examples/preview/plugin-sdk/pack_fpk.py PACKAGE_DIR OUTPUT.fpk` from the repository root. An `.fpk` is a ZIP archive with root `plugin.json`, one native module, optional `resources/`, and optional license notices. Windows and Android each require their matching package. See the [Material Icon Theme](plugins/material_icon/README.md) and [side panel](plugins/side_panel/README.md) examples.

## Sidebar and document library

The sidebar switches between **Files** and **Outline**. **Files** shows the app-owned **Workspace**, mounted directories under **External locations**, and **Recently opened** files and folders. **Outline** shows headings from the current document, highlights the section in view, and jumps to a selected heading while preserving the caret and selection. Resize or hide the sidebar on desktop. On compact hosts, **Show sidebar** opens the drawer and the file name in the header opens the tab switcher.

On hosts with app storage, the first **Save** of a new document creates a RichEditor JSON package in **Workspace**. Each package holds the document and its attachments under a stable ID. Use **Import to Workspace…** or **Import into this folder…** to copy a file and its attachments into the library. Use **Save to Workspace** to copy an open external document into the library and switch the tab to that copy. The library item menu supports renaming, moving, and permanent deletion. The confirmation for a nonempty folder shows the number of affected documents and subfolders. Deleting an open document warns if it has unsaved changes.

**Open file…** opens UTF-8 text directly, including `.txt` and files with unrecognized extensions. Syntax highlighting is optional. On Windows, opening a local non-text file from the file picker, file tree, or an editor drop shows the system's **Open with** dialog. **Open folder…** mounts an external directory and requests write access on platforms that support it, so you can create files and folders from the sidebar. Use **Open folder read-only…** to browse without granting write access. **Remove from external locations** unmounts a folder, and **Recently opened** can reopen a file or remount a folder. If relative images need access to their source directory, use **Locate attachments…**.

On desktop, each editor group has its own tabs. Use **Split editor right** or **Split editor down** in the file menu to open a new group with an empty code tab. You can drag tabs between groups or to an editor edge to split, and resize the groups by dragging their separators. On restart, restored tabs open in one group.

On Windows and Linux, drag files or folders into FreeIDE. The drag badge shows the item type and count. Drop a file in the center of an editor group to open it there. Near an edge, the highlighted half previews the new group. Dropped folders in the editor appear under **External locations**. Dropping onto a writable external folder in the file tree copies the items without overwriting existing entries. A drop on a file row copies into its parent folder.

## Workspace restoration

At startup, FreeIDE restores the recorded active window with its saved tabs, selected tab, and sidebar settings. On hosts that support multiple windows, it also reopens the other recorded windows. Tabs reopen with their last saved contents. If an external source is unavailable or needs authorization, use **Locate again** in its tab to select the file or folder. Closing prompts you to handle any unsaved changes. Closed tabs and windows are removed from the restore record.

Each restored tab returns to its last reading position without moving the caret or opening the software keyboard. FreeIDE tries to find the same paragraph after nearby edits and falls back to the preceding heading when it cannot. Following a document link goes to its heading even if the destination tab has a saved reading position.

Use the title bar to switch between **Reading** and **Editing**. Reading mode keeps text selection, copying, find, outline navigation, and links available. Each tab remembers its mode across workspace restoration. On Android and iOS, a newly opened external document starts in reading mode. Legacy formatted documents in the workspace are read-only.

## Opening and saving files

FreeIDE accepts `.md` and `.markdown` files opened from Windows File Explorer, macOS Finder, and Files on iOS. The Windows installer adds FreeIDE to **Open with**. On Android, file managers can open a Markdown document in FreeIDE by sending it as `text/markdown`. Opening a file starts FreeIDE or opens it in the running app. If FreeIDE can identify an already open file, it switches to its tab.

If a document fails to open, the dialog lists the import issues by file. When Markdown can be converted with reported losses, **Open lossy copy** opens an unsaved tab. Use **Save** to add the copy to **Workspace**, or **Save as…** to choose another destination. The copy can resolve relative attachments from the source folder if it has already been authorized.

Desktop windows have independent tabs and sidebars. The library and **Recently opened** are shared across windows. When saving back to an external file, **Save** checks the original for changes and uses its existing format. **Save as…** creates and binds a file in a writable directory. **Export copy…** creates a separate JSON or Markdown copy.

## Existing document packages

Open old packages to read formatted content, follow links, and browse the outline. Keep the original package folder and its attachments together.

## Settings and shortcuts

open **Settings** from the sidebar or **File actions**. **Appearance** offers eight themes, **Follow system**, and a UI font scale from 85% to 150%. The editor text size is configured separately. **Editor** controls text size and reading width. In **Keyboard**, choose a command and press a combination on a physical keyboard to replace its current shortcuts. Confirming a conflict removes just the overlapping combination from the other command. Clear or restore a command from its shortcut dialog, or use **Restore all defaults** in the keyboard settings. Preferences apply immediately across windows and are restored on launch.

On desktop, open **Command palette…** from **File actions**, or press **Command+Shift+P** on macOS or **Ctrl+Shift+P** on other platforms. Search by command name or a common Chinese alias. Results show the current shortcut and whether the action can run at the current caret or selection. Use the arrow keys and Enter to run a result, or select it directly. Android and iOS omit the menu entry and the **Keyboard** settings page. The shortcuts, including the palette binding, remain available with a physical keyboard.

FreeIDE follows the system language. Its interface supports English, Simplified Chinese, Japanese, Korean, German, French, and Spanish. English is the fallback.

## Find and replace

Open **Find** and expand **Find and replace**. The desktop shortcut is **Command+R** on macOS or **Ctrl+R** on Windows and Linux. On Android, **Ctrl+R** works with a physical keyboard. Use the find bar on the Web to leave the browser reload shortcut available.

Search matches literal, case-sensitive text. Leave **Replace with** empty to delete matching text. Legacy document previews support search and copy.
