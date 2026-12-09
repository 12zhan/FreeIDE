#pragma once

#include <huxerui/pluginkit/contract.h>

namespace freeide::plugins::detail {

constexpr bool IsIdentity(std::string_view id) {
    if (id.empty() || id.size() > 128) return false;
    const auto alphanumeric = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    };
    if (!alphanumeric(id.front())) return false;
    for (char c : id) {
        if (!alphanumeric(c) && c != '.' && c != '_' && c != '-') return false;
    }
    return true;
}

// Mirror PluginKit v1 registration requirements so malformed contracts fail at build time.
constexpr bool ValidContract(std::string_view point, huxerui::pluginkit::ContractInfo contract) {
    if (!IsIdentity(point) || !IsIdentity(contract.id) || contract.version == 0 ||
        contract.fingerprint.size() != 64) return false;
    for (char c : contract.fingerprint) {
        if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return false;
    }
    return true;
}

} // namespace freeide::plugins::detail
