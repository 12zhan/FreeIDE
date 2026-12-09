#pragma once

#include <string>
#include <huxerui/file.h>

namespace folio {

// Stages text before replacement and rejects a file changed since it was opened.
huxerui::IoResult<void> CommitSourceFile(const huxerui::File& target, const std::string& expected,
                                        const std::string& text);

} // namespace folio
