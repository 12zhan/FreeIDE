# FreeIDE Note plugin

This Windows x64 example handles `.note` files. It recognizes a `FreeIDE Note v1` header followed by a newline and displays the remaining UTF-8 text as a read-only preview. Files with an unrecognized header fall back to FreeIDE's normal open behavior. **Save as…** can write the preview to a separate file.

## Build and try it

Use CMake 3.24 or later and match the FreeIDE app's Windows x64 toolchain, shared HuxerUI SDK, and build configuration. These commands use Visual Studio 2022 and Release. Run them from the FreeIDE repository root and substitute your HuxerUI SDK path.

```powershell
cmake -S . -B build/windows -G "Visual Studio 17 2022" -A x64 `
  -DHUXERUI_HOME=C:/path/to/huxerui-sdk
cmake --build build/windows --config Release --target FreeIDE-plugin-sdk

cmake -S plugins/note -B build/note-plugin -G "Visual Studio 17 2022" -A x64 `
  -DHUXERUI_HOME=C:/path/to/huxerui-sdk `
  -DFREEIDE_PLUGIN_SDK="$PWD/build/windows/plugin-sdk/FreeIDE/Release"
cmake --build build/note-plugin --config Release
```

If the Windows app is already configured, use its build directory in the SDK command. For a Ninja cross-build, use `-G Ninja`, the existing `-DCMAKE_TOOLCHAIN_FILE=...`, and `-DCMAKE_BUILD_TYPE=Release` for both configurations. The `FreeIDE-plugin-sdk` target publishes the C++ headers, CMake helper, and ABI stamp. The second build only needs that SDK and HuxerUI.

Create the distribution bundle with the Windows SDK's native tool:

```powershell
& "$PWD/build/windows/plugin-sdk/FreeIDE/Release/hpk.exe" bundle `
  build/note-plugin/packages/freeide-note/Release --output freeide-note.hpk
```

The generated package directory uses native schema-1 `plugin.json`; the bundle has root `bundle.json`. Select the resulting `.hpk` from **File actions → Plugins → Install plugin…** and approve the package. FreeIDE 0.2.0 does not accept old `.fpk` archives; rebuild with the matching SDK. Open [sample.note](sample.note) and check that the preview starts at `This line is displayed by the FreeIDE Note plugin.`

## Author a handler

Implement `freeide::plugins::FileHandler` from [freeide_file_handler.h](../../plugin-sdk/freeide_file_handler.h) and bind it to `freeide::plugins::FileHandlers` with `HPK_EXPORT_PLUGIN`. `OpenText` receives the filename and bytes. Return a UTF-8 string for the preview or `std::nullopt` to decline the file. An empty string is a valid preview. Treat the supplied bytes as input only.

In [plugin.json.in](plugin.json.in), declare `in_process` and the `freeide.file-handlers` extension point. Set `metadata.suffixes` to a nonempty array of dot-prefixed suffixes, such as `[".note"]`. Matching is case-insensitive. The optional `metadata.icon` is one of `text`, `code`, `image`, `archive`, or `data`.

FreeIDE fetches [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit/tree/973979548154ceeb0459d168f1da944f171eadf5) at commit `973979548154ceeb0459d168f1da944f171eadf5`. For offline builds, pass `-DFETCHCONTENT_SOURCE_DIR_FREEIDE_PLUGINKIT=/path/to/checkout` with a checkout at that commit. Lib-PluginKit is MIT-licensed. The SDK and sample package include its license notice.
