#pragma once

#include <iosfwd>
#include <string_view>
#include <vector>

namespace folio {

#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
int HandleCliPlugin(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err, bool chinese);
#endif

} // namespace folio
