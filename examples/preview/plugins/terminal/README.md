# FreeIDE Terminal Plugin

In-process side-panel terminal plugin (`freeide.terminal`) built with [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) (`HuxerUI::Terminal`) for FreeIDE's `freeide.side-panels` extension point.

## Features

- Embeds `huxerui::terminal::Terminal(...)` (backed by `libvterm` and `utf8proc`) in the right workbench rail.
- Opens a local PTY shell (`OpenShellAsync`) in the active `ProjectContext` directory on Windows (ConPTY), Linux, and macOS.
- Falls back to `CreateCommandSession` with built-in workspace commands (`pwd`, `ls`, `echo`, `help`, `clear`) on platforms without local PTY support (such as Android).
- Provides toolbar actions for **Ctrl+C** (`Interrupt()`) and **Restart**, plus a live terminal grid status bar.

## Build

Use CMake 3.24 or newer and the same HuxerUI SDK, compiler ABI, and configuration as the target FreeIDE build. Publish the app SDK with `FreeIDE-plugin-sdk`, then configure and package:

```sh
cmake -S examples/preview/plugins/terminal -B build-terminal \
  -DHUXERUI_HOME="$HUXERUI_HOME" \
  -DFREEIDE_PLUGIN_SDK="/path/to/FreeIDE-plugin-sdk/CONFIG"
cmake --build build-terminal --config CONFIG --target freeide-terminal-package
python3 /path/to/FreeIDE-plugin-sdk/pack_fpk.py \
  build-terminal/packages/freeide-terminal/CONFIG freeide-terminal.fpk
```

The build pins `HuxerUI/Lib-Terminal` `v0.1.0` (`2ec7d8e04df3abfd6549603da0dd2c8cdc3d9843`). For offline builds, pass `-DFETCHCONTENT_SOURCE_DIR_HUXERUI_TERMINAL=/path/to/Lib-Terminal`.
