#pragma once

#include "freeide_contract_identity.h"

#include <optional>
#include <string>

namespace freeide::plugins {

class FileHandler {
public:
    virtual ~FileHandler() = default;

    // Interpret the supplied file bytes as plain UTF-8 text without modifying the source.
    // Return nullopt to decline the file. An empty string is a successful empty preview.
    virtual std::optional<std::string> OpenText(const std::string& name, const std::string& bytes) = 0;
};

inline constexpr huxerui::pluginkit::ExtensionPoint<FileHandler> FileHandlers{"freeide.file-handlers"};

} // namespace freeide::plugins

namespace huxerui::pluginkit {

// In-process C++ contract. Update the version and fingerprint for incompatible changes.
template<>
struct Contract<freeide::plugins::FileHandler> {
    static constexpr ContractInfo Info{"freeide.file-handler", 1,
        "26732c026d6f98f6171fe96e39aa45933ff7ac3694f2bcbf64192288284d016a"};
};

static_assert(freeide::plugins::detail::ValidContract(freeide::plugins::FileHandlers.id,
    Contract<freeide::plugins::FileHandler>::Info), "Invalid FreeIDE file handler contract");

} // namespace huxerui::pluginkit
