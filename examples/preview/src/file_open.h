#pragma once

#include "attachments.h"

#include <huxerui/window.h>

namespace folio {

// Opens ordinary external text as source, independently of syntax highlighting.
// A successful empty result lets the caller offer the system's opening options.
// Library and document-package compatibility is handled separately.
huxerui::Task<huxerui::IoResult<std::optional<DocumentSource>>> ResolveFileOpen(FileSource source);
bool OpenWithSystem(const huxerui::WindowHandle& window, const huxerui::File& file);

} // namespace folio
