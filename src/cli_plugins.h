#pragma once

#include <iosfwd>
#include <string_view>
#include <vector>

namespace folio {

#if defined(_WIN32) && defined(FREEIDE_HAS_PLUGINKIT)
inline constexpr std::string_view kPluginList = "plugin list";
inline constexpr std::string_view kPluginBrowse = "plugin browse";
inline constexpr std::string_view kPluginInstall = "plugin install <file.fpk> --yes";
inline constexpr std::string_view kPluginUpdate = "plugin update <file.fpk> --yes";

int HandleCliPlugin(const std::vector<std::string_view>& args, std::ostream& out, std::ostream& err, bool chinese);
#endif

} // namespace folio
