#pragma once

#include "freeide_contract_identity.h"
#include <huxerui/resource.h>

#include <optional>
#include <string>

namespace freeide::plugins {

struct IconRequest {
    std::string name;
    std::string relative_path;
    std::string language;
    bool folder = false;
    bool expanded = false;
    bool root = false;
    bool light = false;
};

class IconTheme {
public:
    virtual ~IconTheme() = default;
    virtual std::optional<huxerui::ImageAsset> Resolve(const IconRequest& request) = 0;
};

inline constexpr huxerui::pluginkit::ExtensionPoint<IconTheme> IconThemes{"freeide.icon-themes"};

} // namespace freeide::plugins

namespace huxerui::pluginkit {

template<>
struct Contract<freeide::plugins::IconTheme> {
    static constexpr ContractInfo Info{"freeide.icon-theme", 1,
        "c6a59920eaf6ec2a4d74d8470466486ea7e241ddfec4f2fdbf55e3f4ba2ef904"};
};

static_assert(freeide::plugins::detail::ValidContract(freeide::plugins::IconThemes.id,
    Contract<freeide::plugins::IconTheme>::Info), "Invalid FreeIDE icon theme contract");

} // namespace huxerui::pluginkit
