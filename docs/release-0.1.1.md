# FreeIDE 0.1.1

This release introduces automatic selection from a single multi-platform FPK and desktop editor extensions.

- One schema-2 FPK can contain several target/ABI modules with shared resources. Installation selects exactly one matching module. Legacy schema-1 packages remain supported; FreeIDE 0.1.0 cannot read schema 2.
- Windows desktop plugins can register editor behavior, settings pages, and editor-scoped status entries. The editor-extension contract is version 2; earlier experimental version-1 editor plugins must be rebuilt.
- The compact status bar sits below each editor. Entries support text or an icon with text, tooltips and actions. Users can move entries left/right, hide them, set each side's visible count and expand overflow menus. Preferences persist across sessions.
- Vim is an independent plugin, not bundled into the application. Its mode status and configurable keybindings demonstrate these interfaces. The first supported Vim package target is Windows x64.
- Native text admission is separate from document read-only state. Modal editing can block typing and IME while retaining controller edits and ordinary native clipboard shortcuts.
- Linux packages declare their GLES runtime dependency. Linux native editor hosting is experimental and opt-in; this release does not advertise a production Linux/macOS Vim package.

Validation before publishing includes Windows and Android host/SDK builds, native status-bar and plugin lifecycle tests, settings persistence, FPK/Python regressions, and independent Vim engine/settings-page tests. Cross-compilation is not a substitute for interactive Windows testing; record any remaining platform validation limits alongside the release artifacts.

Do not replace or modify existing v0.1.0 assets. Production repository signing remains governed by the separate signing plan.
