#pragma once

#include <functional>
#include <vector>

#include <huxerui/file.h>
#include <huxerui/window.h>

namespace folio {

#if defined(_WIN32)
// Replaces the HuxerUI 0.5 Windows file-only receiver so Explorer can also drop directories.
// The returned cleanup must run on the owning window thread.
std::function<void()> InstallWindowsDrop(huxerui::WindowHandle window,
                                        std::function<void(std::vector<huxerui::File>)> receive);

// Checks whether the current process can modify this path without creating or truncating it.
bool WindowsDropCanWrite(const huxerui::File& file, huxerui::FileType type);
#endif

} // namespace folio
