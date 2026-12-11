# FreeIDE

FreeIDE is a standalone source-code editor built with Lib-CodeEditor and HuxerUI. It includes a code workspace, SweetLine syntax highlighting, the bundled Maple Mono font, native plugins, and a desktop command line. Its Android application ID is `com.xiaoa.freeide`.

The [distribution and ecosystem plan](docs/ecosystem-plan.md), [signing proposal](docs/signing-plan.md), [plugin API audit](docs/plugin-api-audit.md), and [test report](docs/ecosystem-test-report.md) distinguish currently available releases from planned signed repositories and plugin-market capabilities.

## Code editor settings

The code editor defaults to the bundled Maple Mono font from the Lib-CodeEditor preview. In **Settings → Editor**, select **Maple Mono (built in)** or **Use system monospace**, or enter the name of an installed font family and select **Apply**. The code editor and font preview use the same setting. Maple Mono is distributed under the [SIL Open Font License 1.1](resources/raw/fonts/MapleMono-LICENSE.txt).

In **Settings → Syntax rules**, choose **Load template**, edit the SweetLine JSON, and select **Install rule**. You can also choose **Import JSON…** to install a standalone grammar from disk. Set `name`, `fileSuffixes`, and `states.default`. For example, the template includes the `.demo` extension and highlights `let`, `print`, and `#` comments. Rules with the same name replace the installed version. The most recently installed rule for an extension takes precedence. Installed rules and the font preference persist across launches.

## Build and run

The `FreeIDE` CMake target in this directory builds the app with HuxerUI 0.5.5. Run `git submodule update --init --recursive` from the repository root to initialize the pinned Lib-CodeEditor dependency.

Run these commands from this directory. The Android example selects Java 17 on macOS.

```sh
huxerui run macos --config debug
huxerui run android --config debug --abi arm64-v8a --java-home "$(/usr/libexec/java_home -v 17)"
```

### Build from a separate app directory

Copy this directory as the app source root, keeping its platform directories, resources, and plugin SDK sources together. Include the repository's [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES) at the new app root for Linux DEB/RPM packages.

| Dependency | Default in this repository | Use a local checkout | Fetch the pinned source |
| --- | --- | --- | --- |
| Lib-CodeEditor | `third_party/Lib-CodeEditor` submodule | `FOLIO_CODEEDITOR_SOURCE_DIR` | `FOLIO_FETCH_CODEEDITOR=ON` |

A nonempty CMake cache value takes precedence over the environment variable of the same name. An explicit checkout takes precedence over fetching. Use absolute paths for external checkouts and initialize Lib-CodeEditor's submodules recursively. The pinned fetch initializes the required SweetEditor and SweetLine submodules automatically.

For example, configure and build the extracted app on Linux with an installed HuxerUI SDK. Use the SDK's supported compiler and Linux system development dependencies, including GTK 4.14 or later.

```sh
CC=clang-19 CXX=clang++-19 cmake -S /path/to/freeide-app -B /path/to/build -G Ninja \
  -DHUXERUI_HOME=/path/to/huxerui-sdk \
  -DFOLIO_FETCH_CODEEDITOR=ON
cmake --build /path/to/build --target FreeIDE
```

When using `huxerui` to build or package, export the same values in the invoking shell so library graph discovery and the native build use the same editor choices. Start with clean build directories if they contain different explicit CMake overrides. This applies to Android's Gradle build and iOS's Xcode build. For example, run this from the extracted app root with the Android SDK and NDK configured.

```sh
FOLIO_FETCH_CODEEDITOR=ON \
  huxerui build android --sdk "$HUXERUI_HOME" --abi arm64-v8a --config release
```

The Lib-CodeEditor fetch uses upstream commit `4e67fd0c33a927f49727f22b90b02862ddd7d3ab`, matching the repository's submodule.

## Desktop command line

Invoke the FreeIDE executable from your terminal. On macOS, use the executable inside the app bundle (`FreeIDE.app/Contents/MacOS/FreeIDE`). On Windows, FreeIDE is a GUI executable. Use `Start-Process -Wait -NoNewWindow` in PowerShell or `start "" /wait` at an interactive `cmd.exe` prompt when you need to wait for completion.

```sh
FreeIDE help
FreeIDE --lang zh help
FreeIDE version
FreeIDE agent
```

On Windows builds with PluginKit, `plugin list` shows installed plugins and `plugin browse` prints the [Free-IDE GitHub organization](https://github.com/Free-IDE). Download a native Windows `.hpk` bundle from a plugin repository's Releases page. Run `plugin install <file.hpk> --yes` to install it or `plugin update <file.hpk> --yes` to stage a different version of an installed plugin with the same ID. `--yes` explicitly authorizes installing or updating native code. Use packages from sources you trust. Close the FreeIDE GUI before running `list`, `install`, or `update` so the CLI can open the same plugin profile. Launch the GUI again to apply a staged update.

The CLI returns `0` on success, `1` on operation failure, and `2` on invalid usage.

## Native plugins

FreeIDE supports in-process file handlers, icon themes, and side panels on Windows and Android. Use CMake 3.24 or later. Build the `FreeIDE-plugin-sdk` target to publish the headers and ABI stamp for your platform. Android plugin builds also use the shared runtime published by that target and `ANDROID_STL=c++_shared`. See the [standalone `.note` example](plugins/note/README.md) for a Windows file handler.

Open **File actions → Plugins → Install plugin…** and select a native `.hpk` bundle. PluginKit asynchronously inspects the package, selects the current target and presents metadata for approval. Installation binds the approved payload and complete ZIP digests, then reverifies them before commit. The Plugins page reports installation phases and errors.

Build each platform normally, then use the matching upstream `hpk bundle PACKAGE_DIR... --output my-plugin.hpk` tool. Distribution uses upstream `bundle.json` and `targets/<target>/` payloads directly. See the [native bundle migration guide](docs/multiplatform-fpk.md).

This is a breaking migration: the custom FreeIDE `.fpk` readers and Python packer are removed, and old `.fpk` packages are not accepted. Rebuild plugins against the new SDK and distribute native bundles. Historical clients and releases remain unchanged. See the [Material Icon Theme](plugins/material_icon/README.md) and [side panel](plugins/side_panel/README.md) examples.

## Built-in terminal

Use **Terminal** in the lower part of the left workbench rail to show a resizable bottom tool window, then select **New Terminal**. Registered bottom plugin panels share this area; their selection and height are restored with the workspace. Settings sits at the foot of the same rail. The bundled module uses pinned [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal/tree/cbf4c36288f20bdf699c7521f146c715a5f88e2b); it is compiled into FreeIDE rather than installed as an external HPK. Windows uses ConPTY with `cmd.exe`; Linux/macOS use the local shell. New sessions start in the selected project's local directory when available. Hiding the panel preserves sessions; closing a tab or window awaits cleanup. **Settings → Terminal** (also available from the terminal header) controls font family, size, history and background mode. The default follows the application's palette and updates existing terminals live; font changes are live as well. History limits apply to newly created sessions.

Android, iOS and Web provide a clearly labeled **Application commands** console (`help`, `clear`, `pwd`, `project`, `echo`), because upstream does not provide local shell/PTY support on these platforms. See the [terminal module guide](plugins/terminal/README.md) for lifecycle and platform details.

## Files and sidebar

The sidebar shows mounted directories under **External locations**, and **Recently opened** files and folders. Resize or hide the sidebar on desktop. On compact hosts, **Show sidebar** opens the drawer and the file name in the header opens the tab switcher.

**Open file…** opens UTF-8 text directly, including `.txt` and files with unrecognized extensions. Syntax highlighting is optional. On Windows, opening a local non-text file from the file picker, file tree, or an editor drop shows the system's **Open with** dialog. **Open folder…** mounts an external directory and requests write access on platforms that support it, so you can create files and folders from the sidebar. Use **Open folder read-only…** to browse without granting write access. **Remove from external locations** unmounts a folder, and **Recently opened** can reopen a file or remount a folder.

On desktop, each editor group has its own tabs. Use **Split editor right** or **Split editor down** in the file menu to open a new group with an empty code tab. You can drag tabs between groups or to an editor edge to split, and resize the groups by dragging their separators. On restart, restored tabs open in one group.

On Windows and Linux, drag files or folders into FreeIDE. The drag badge shows the item type and count. Drop a file in the center of an editor group to open it there. Near an edge, the highlighted half previews the new group. Dropped folders in the editor appear under **External locations**. Dropping onto a writable external folder in the file tree copies the items without overwriting existing entries. A drop on a file row copies into its parent folder.

## Workspace restoration

At startup, FreeIDE restores the recorded active window with its saved tabs, selected tab, and sidebar settings. On hosts that support multiple windows, it also reopens the other recorded windows. Tabs reopen with their last saved contents. If an external source is unavailable or needs authorization, use **Locate again** in its tab to select the file or folder. Closing prompts you to handle any unsaved changes. Closed tabs and windows are removed from the restore record.

When upgrading from an earlier release, legacy formatted-document and package tabs are omitted from restoration. FreeIDE preserves the original workspace metadata as `workspace.json.legacy` before writing the migrated state; existing package directories are left on disk. Markdown and JSON files open directly as plain source text, preserving their contents.

## Opening and saving files

FreeIDE opens text files from Windows File Explorer, macOS Finder, and Files on iOS. The Windows installer adds FreeIDE to **Open with**. Opening a file starts FreeIDE or opens it in the running app. If FreeIDE can identify an already open file, it switches to its tab.

Desktop windows have independent tabs and sidebars. **Recently opened** is shared across windows. When saving back to an external file, **Save** checks the original for changes. **Save as…** creates and binds a file in a writable directory.

## Settings and shortcuts

Open **Settings** from the sidebar or **File actions**. **Appearance** offers eight themes, **Follow system**, and a UI font scale from 85% to 150%. The editor text size is configured separately. **Editor** controls text size. In **Keyboard**, choose a command and press a combination on a physical keyboard to replace its current shortcuts. Confirming a conflict removes just the overlapping combination from the other command. Clear or restore a command from its shortcut dialog, or use **Restore all defaults** in the keyboard settings. Preferences apply immediately across windows and are restored on launch.

On desktop, open **Command palette…** from **File actions**, or press **Command+Shift+P** on macOS or **Ctrl+Shift+P** on other platforms. Search by command name or a common Chinese alias. Results show the current shortcut and whether the action can run at the current caret or selection. Use the arrow keys and Enter to run a result, or select it directly. Android and iOS omit the menu entry and the **Keyboard** settings page. The shortcuts, including the palette binding, remain available with a physical keyboard.

FreeIDE follows the system language. Its interface supports English, Simplified Chinese, Japanese, Korean, German, French, and Spanish. English is the fallback.

## Find and replace

Open **Find** and expand **Find and replace**. The desktop shortcut is **Command+R** on macOS or **Ctrl+R** on Windows and Linux. On Android, **Ctrl+R** works with a physical keyboard. Use the find bar on the Web to leave the browser reload shortcut available.

Search matches literal, case-sensitive text. Leave **Replace with** empty to delete matching text.
