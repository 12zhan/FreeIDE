# Built-in Terminal

This in-process static module implements the public `freeide::plugins::ToolWindow`
interface. It links `HuxerUI::Terminal` and is built on every application platform;
it does not use HPK loading or handwritten asynchronous SDK dispatch.

Create one `CreateTerminalTool()` instance per workbench window on the UI thread.
Keep that instance when hiding the panel, compose its `Content()` in the bounded
bottom panel (the workbench starts at a resizable 240-unit height), and await `CloseAsync()`
on window shutdown before releasing the owner. Factory construction and content
composition do not launch a process or create a terminal session. The first
session starts only when the user chooses **New Terminal**.

On Windows the module opens `%COMSPEC%` (falling back to System32's `cmd.exe`)
with `/Q`. Linux and macOS use an existing absolute `$SHELL` path, falling back
to `/bin/sh`. A launch snapshots the current window's `ProjectContext`; its local
project directory becomes the child working directory. A project without a local
directory leaves the working directory unspecified. Existing sessions remain
bound to their original project when the user switches projects.

Android, iOS, and Web show **Application commands**, with registered `pwd`,
`project`, and `echo` commands plus Lib-Terminal's built-in `help` and `clear`.
This is explicitly labeled as application commands, and the UI states that local
shells are unsupported. Native terminal errors, including `Unsupported`, are
shown directly; a failed desktop launch never substitutes a command session.

Each window owns its tabs and model. Switching tabs mounts only the selected
session's interactive terminal view; hidden sessions retain output, history,
and drafts. Closing a tab awaits native session cleanup before removing it.
Panel hiding does not close sessions or cancel in-flight native launches.
Window shutdown rejects new launches, drains already-started launches and tab
close operations, then awaits every remaining session's `CloseAsync()`. This
avoids discarding a worker's process handle by canceling its suspended launch
continuation. The host must keep the application task scope alive until the
window's awaited shutdown completes.
