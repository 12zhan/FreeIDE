# FreeIDE side panel example

This standalone native plugin contributes **Left counter** and **Right counter** to the FreeIDE workbench. Each mount owns an independent counter. Use **Add one** and **Reset** to exercise native HuxerUI controls. The package declares two factories at the same extension point and demonstrates the default glyph on the right panel.

Build the `FreeIDE-plugin-sdk` target in the FreeIDE app's existing CMake build directory to publish the host headers and C++ ABI stamp. On Android, use the CMake build directory for the matching ABI and configuration. The SDK target also publishes the Android shared runtime needed at link time.

## Windows x64

Run from the FreeIDE repository root. Use CMake 3.24 or newer and the same MSVC-ABI toolchain, shared HuxerUI SDK, and configuration as the host.

```powershell
cmake -S plugins/side_panel -B build/windows-side-panel `
  -G "Visual Studio 17 2022" -A x64 `
  -DHUXERUI_HOME=C:/path/to/huxerui-sdk `
  -DFREEIDE_PLUGIN_SDK="$PWD/build/windows/plugin-sdk/FreeIDE/Release"
cmake --build build/windows-side-panel --config Release --target freeide-side-panel-package
```

Create the distribution bundle with the Windows SDK's native tool:

```powershell
& "$PWD/build/windows/plugin-sdk/FreeIDE/Release/hpk.exe" bundle `
  build/windows-side-panel/packages/freeide-side-panel/Release --output side-panel-windows.hpk
```

## Android

Use the host's NDK, Android platform level, ABI, HuxerUI SDK, and CMake configuration. Android plugins require `ANDROID_STL=c++_shared`. This example targets arm64 with API 23 and the host's `RelWithDebInfo` configuration.

```sh
cmake -S plugins/side_panel -B build/android-side-panel -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/ndk/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-23 -DANDROID_STL=c++_shared \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DHUXERUI_HOME=/path/to/huxerui-sdk \
  -DFREEIDE_PLUGIN_SDK=/path/to/android-cmake-build/plugin-sdk/FreeIDE/RelWithDebInfo
cmake --build build/android-side-panel --target freeide-side-panel-package
```

Run the upstream `hpk` tool for your build machine, then copy the bundle to your device:

```sh
hpk bundle build/android-side-panel/packages/freeide-side-panel/RelWithDebInfo \
  --output side-panel-android.hpk
```

On Windows, use the SDK's `hpk.exe`. To target `x86_64`, use that ABI and the corresponding host SDK output.

## Install and try it

The generated package directory uses native schema-1 `plugin.json`; the distribution bundle has root `bundle.json`. FreeIDE 0.2.0 does not accept old `.fpk` archives; rebuild with the matching SDK.

Open **File actions → Plugins → Install plugin…**, choose the `.hpk` bundle for your platform, and approve it. Open both counters and increment each independently. Disable or remove the package with a panel open to exercise detachment.

## Author a panel

Implement `freeide::plugins::SidePanel` from [freeide_side_panel.h](../../plugin-sdk/freeide_side_panel.h). Its `Content()` method returns a HuxerUI view on the UI thread. Put panel state in the instance or view. The host retains the extension handle for the lifetime of the mounted view and its callbacks.

In [plugin.json.in](plugin.json.in), declare one `freeide.side-panels` entry per `BindExtension` call and keep those entries in binding order. Each entry needs a package-local `id`, a nonempty single-line `title` of at most 128 UTF-8 bytes, and a `side` of `left`, `right`, or `bottom`. Bottom panel controls appear in the lower left workbench rail and share the resizable area below the editor with the bundled Terminal. The workspace retains the selected bottom panel and its height. Panel IDs and optional `icon` names start with a lowercase ASCII letter or digit and use lowercase ASCII letters, digits, periods, underscores, or hyphens. The `icon` value is a host glyph hint. Omission and unrecognized hints use a default glyph.
