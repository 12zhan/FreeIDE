# Material Icon Theme for FreeIDE

The `freeide.material_icon` package implements FreeIDE’s `freeide.icon-themes` extension point through Lib-PluginKit. It is an in-process Windows x64 plugin for the MSVC ABI.

## Build and install

Use CMake 3.24 or later, a matching shared HuxerUI SDK, and the FreeIDE plugin SDK published for your build configuration. Run these commands from the FreeIDE repository root with your HuxerUI SDK path.

```powershell
cmake -S plugins/material_icon -B build/windows-material-icon `
  -G "Visual Studio 17 2022" -A x64 `
  -DHUXERUI_HOME=C:/path/to/huxerui-sdk `
  -DFREEIDE_PLUGIN_SDK="$PWD/build/windows/plugin-sdk/FreeIDE/Release"
cmake --build build/windows-material-icon --config Release --target freeide-material-icon-package
```

For a Ninja cross-build, use `-G Ninja`, the Windows x64 MSVC-ABI toolchain you used for FreeIDE, and `-DCMAKE_BUILD_TYPE=Release`. The HuxerUI SDK must include its resource compiler (`hrc`) for your build machine. Compilation uses only the local SDKs and bundled data.

Create the distribution bundle with the Windows SDK's native tool:

```powershell
& "$PWD/build/windows/plugin-sdk/FreeIDE/Release/hpk.exe" bundle `
  build/windows-material-icon/packages/freeide-material-icon/Release --output material-icon.hpk
```

The generated package directory uses native schema-1 `plugin.json`; the bundle has root `bundle.json`. Select the resulting `.hpk` from **File actions → Plugins → Install plugin…**. FreeIDE 0.2.0 does not accept old `.fpk` archives; rebuild with the matching SDK.

## Matching and assets

File matching tries the most specific relative-path association first, then the filename, longest compound extension, optional language ID, and default file icon. Paths accept either slash style and use ASCII case folding, matching the XIDE resolver. Folder matching uses the open or closed table, checks root associations first when applicable, and falls back to the corresponding generic folder or root icon. A light entry overrides the normal entry for the same selector and key.

The package contains 1,192 original 64×64 PNGs and 13,323 associations from XIDE’s export of Material Icon Theme 5.39.0. The export used the Angular icon pack and resvg 0.45.1. The original PNG bytes are bundled in a single HuxerUI raw asset. The map, upstream MIT license and provenance are bundled alongside it. Lib-PluginKit includes the complete resource tree in its install approval digest. The plugin loads the encoded bytes when it creates the extension and constructs each `ImageAsset` on first use. Subsequent requests return a copy that shares the cached image storage. Icon resolution performs no file I/O.

[Material Icon Theme upstream commit](https://github.com/material-extensions/vscode-material-icon-theme/tree/a7ffd480d308a153b95cf241999dbaaa58bf4992) · [XIDE export provenance](resources/raw/upstream.json) · [Original icon map](resources/raw/icon-theme.map) · [Material Icon Theme MIT license](resources/raw/LICENSE) · [Lib-PluginKit MIT license](resources/raw/LICENSE-Lib-PluginKit.txt)
