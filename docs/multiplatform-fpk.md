# One .fpk for multiple platforms

A schema 2 `.fpk` is one ZIP archive with one root `plugin.json`, a declarative list of native modules, and one shared resources tree. It contains native modules directly, rather than nested `.fpk` or bundle ZIP files. There is no installer script, shell command, or executable platform-selection hook.

FreeIDE currently integrates the native plugin host on **Windows x64 MSVC and Android**. Linux and macOS entries describe future host targets; including them in an archive does not enable FreeIDE plugin hosting on those platforms. The target names below were checked against `_hpk_package_target` in the pinned [Lib-PluginKit revision e33d3c2605a36565aea6474e2133b129ef48c77b](https://github.com/HuxerUI/Lib-PluginKit/blob/e33d3c2605a36565aea6474e2133b129ef48c77b/cmake/PluginKit.cmake).

| Exact target | Required module filename |
| --- | --- |
| `windows-x86_64-msvc` | `plugin.dll` |
| `linux-x86_64-gnu` | `plugin.so` |
| `linux-aarch64-gnu` | `plugin.so` |
| `macos-x86_64` | `plugin.dylib` |
| `macos-arm64` | `plugin.dylib` |
| `android-arm64-v8a` | `plugin.so` |
| `android-x86_64` | `plugin.so` |

## Build and pack

Continue to build each module with its matching published FreeIDE SDK, toolchain, runtime, and configuration. The packer does not compile modules, inspect machine-code architectures, or make incompatible C++ ABIs compatible. Preserve each generated package's exact `cpp_abi`; do not invent a common ABI for Windows and Android.

The existing single-platform command and Python `pack(root, output)` function remain available. A schema 1 package keeps its original manifest bytes and root module:

```sh
python3 plugin-sdk/pack_fpk.py build/windows/packages/my_plugin/Release my-plugin-windows.fpk
```

To merge generated package **directories**, use:

```sh
python3 plugin-sdk/pack_fpk.py combine my-plugin.fpk \
  build/windows/packages/my_plugin/Release \
  build/android/packages/my_plugin/Release
```

`combine` requires at least two directories and accepts schema 1 or schema 2 inputs. Input `.fpk` archives are not accepted. Its output is always schema 2. It checks every input before writing and creates the output exclusively, outside every input directory. Existing output files are never overwritten.

Common metadata must be identical across inputs: `id`, `version`, `execution_modes`, `extensions`, and optional `settings`. Object key order is immaterial; array order and JSON value types are significant. Omitted `settings` differs from an explicit empty array. Schema version, target, ABI, and existing module paths are the only per-input differences that the merger removes or relocates.

All shared resources and allowed root license notices must have the same paths and exact bytes. Missing or extra files, differing notice bytes, differently spelled directory names, and missing or extra empty resource directories fail explicitly. The merger hashes file bytes in chunks, compares complete file and directory sets, and writes the shared tree once. This comparison does not depend on source directory enumeration order or native path separators. If independently generated HuxerUI resource indexes differ between builds, arrange for the same shared resource package to be staged in every input; the merger does not guess which platform's resources are authoritative.

The merger generates paths such as `modules/windows-x86_64-msvc/artifact1/plugin.dll` and `modules/android-arm64-v8a/artifact2/plugin.so`. The ordinal keeps paths unique when several ABIs for one target are included. Duplicate `(target, cpp_abi)` pairs remain invalid, even when their module bytes match.

## Schema 2 layout

A manually assembled schema 2 directory can also be packed with the original `PACKAGE_DIR OUTPUT.fpk` command:

```text
my-plugin/
  plugin.json
  modules/
    windows-x86_64-msvc/artifact1/plugin.dll
    android-arm64-v8a/artifact2/plugin.so
  resources/
    huxerui/resources.bin
    raw/icon.png
  LICENSE-Lib-PluginKit.txt
```

Its manifest is:

```json
{
  "schema_version": 2,
  "id": "example.plugin",
  "version": "1.2.3",
  "execution_modes": ["in_process"],
  "extensions": [
    {"point": "freeide.side-panels", "metadata": {"id": "main", "title": "Example", "side": "left"}}
  ],
  "artifacts": [
    {
      "target": "windows-x86_64-msvc",
      "cpp_abi": "example-windows-sdk-abi",
      "module": "modules/windows-x86_64-msvc/artifact1/plugin.dll"
    },
    {
      "target": "android-arm64-v8a",
      "cpp_abi": "example-android-sdk-abi",
      "module": "modules/android-arm64-v8a/artifact2/plugin.so"
    }
  ]
}
```

The sample ABI strings are placeholders; use the strings from the actual generated packages. The root permits exactly `schema_version`, `id`, `version`, `execution_modes`, `extensions`, `artifacts`, and optional `settings`. Schema 2 has no root `target` or `cpp_abi`. Settings retain the pinned PluginKit declarations; the packer carries them unchanged, and the host remains responsible for validating their full semantics and referenced resources.

`artifacts` contains 1–64 objects. Every object has exactly `target`, `cpp_abi`, and `module`. Targets must come from the table. ABI identities must contain 1–256 printable ASCII bytes. Each module path must be `modules/<one or more safe directory components>/<required module filename>`. Artifact identities and portable module paths must be unique. The only files allowed outside declared modules are root `plugin.json`, files under `resources/`, and root `LICENSE`, `LICENSE.txt`, or `LICENSE-Lib-PluginKit.txt`. Undeclared modules, extra module directories, extra root entries, and scripts are rejected. Only directories needed by declared modules and the optional resource tree are permitted.

JSON duplicate keys at any depth, nonfinite numbers, invalid UTF-8, excessive nesting, and boolean or noninteger schema versions are rejected. Plugin IDs, versions, extension points, execution modes, and extension structure follow the pinned PluginKit constraints. Schema 1 continues to use root `target`, root `cpp_abi`, and its one target-appropriate root module.

## Installation and compatibility

The schema 2 aware FreeIDE installer selects the unique artifact matching the running host's exact target and C++ ABI. A missing compatible artifact is an installation error. Including multiple ABIs for a target permits one download to cover distinct host builds; it does not bypass runtime ABI validation.

The selected artifact is mapped to a normal schema 1 package for the pinned PluginKit manager: replace `schema_version` with `1`, add the selected root `target` and `cpp_abi`, remove `artifacts`, and put the selected bytes at root `plugin.dll`, `plugin.so`, or `plugin.dylib`. Common metadata, shared resources, and permitted notices accompany that selected module. Other platform modules are not installed into the normalized package. The manager still performs its normal extension, settings, module, and ABI checks. Package approval and staging belong to the installer, rather than to the packer.

Older clients and the pinned upstream PluginKit manager cannot read schema 2 archives directly. Distribute schema 1 platform-specific packages as well when supporting older FreeIDE releases. There is no automatic fallback where an old client discovers or executes a module from `modules/`.

## Limits and portable paths

Both packing commands enforce these limits before or while writing:

| Item | Limit |
| --- | --- |
| Final compressed `.fpk` | 128 MiB |
| Total unpacked file bytes | 384 MiB |
| Each declared native module | 64 MiB, nonempty |
| Root manifest | 64 KiB, nonempty |
| Files and directories combined | 8,192 |
| Manifest JSON nesting | 16 |
| UTF-8 path | 480 bytes, 24 components |
| Each path component | 255 UTF-8 bytes |

Paths are relative and slash-separated. Empty components, traversal components, Windows device names, backslashes, colons, control characters, Windows-reserved punctuation, and trailing dots or spaces are invalid. Case-colliding files and directories are rejected on every build host, including collisions only in parent directory names. Symlinks, Windows junctions/reparse points, and special files are rejected for package roots, ancestors, and all scanned entries. Resource directory entries, including empty directories, are preserved as plain ZIP directories. The packer refuses links instead of dereferencing them.

Run the standalone packer regression suite without a native SDK:

```sh
python3 -m unittest discover -s tests -p test_pack_fpk.py -v
```
