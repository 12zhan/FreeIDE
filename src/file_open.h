#pragma once

#include "file_source.h"

#include <huxerui/window.h>

namespace folio {

// Opens ordinary external text as source, independently of syntax highlighting.
// A successful empty result lets the caller offer the system's opening options.
huxerui::Task<huxerui::IoResult<std::optional<std::string>>> ResolveFileOpen(FileSource source);
bool OpenWithSystem(const huxerui::WindowHandle& window, const huxerui::File& file);

} // namespace folio
