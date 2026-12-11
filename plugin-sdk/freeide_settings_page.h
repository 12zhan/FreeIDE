#pragma once

#include "freeide_contract_identity.h"
#include <huxerui/view.h>

namespace freeide::plugins {

// Desktop settings extension. The host retains this interface while its view and
// callbacks are mounted. Persist plugin-owned preferences in PluginContext::DataDirectory.
class SettingsPage {
public:
    virtual ~SettingsPage() = default;
    virtual huxerui::View Content() = 0;
};
// Metadata: package-local id, single-line title, optional array of search keywords.
inline constexpr huxerui::pluginkit::ExtensionPoint<SettingsPage> SettingsPages{"freeide.settings-pages"};

} // namespace freeide::plugins

namespace huxerui::pluginkit {
template<> struct Contract<freeide::plugins::SettingsPage> {
    static constexpr ContractInfo Info{"freeide.settings-page", 1,
        "476859cbea9d9e56409c5fa15385bb1194c0b4c44f815fa34997ad10ed2790c8"};
};
static_assert(freeide::plugins::detail::ValidContract(freeide::plugins::SettingsPages.id,
    Contract<freeide::plugins::SettingsPage>::Info));
} // namespace huxerui::pluginkit
