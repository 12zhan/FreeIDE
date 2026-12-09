#include <freeide_icon_theme.h>
#include <huxerui/pluginkit/plugin.h>

#include "icon_map.h"

#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Build with the configuration and C++ ABI of the published FreeIDE plugin SDK");

namespace {

constexpr std::string_view resource_namespace = "freeide_material_icon";
constexpr float icon_scale = 4.0F;

huxerui::RawAsset Raw(const huxerui::Resources& resources, std::string_view path) {
    return resources.GetRawResource(huxerui::RawResource(resource_namespace, "raw/" + std::string(path)));
}

void CheckPng(const huxerui::Bytes& bytes, const std::string& path) {
    // PNG signature and opening IHDR chunk, including both 64-pixel dimensions.
    constexpr std::string_view header("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\0\x40\0\0\0\x40", 24);
    if (bytes.size() < 33 || bytes.size() > 128 * 1024 ||
        std::string_view(reinterpret_cast<const char*>(bytes.data()), header.size()) != header) {
        throw std::invalid_argument("Invalid material icon PNG: " + path);
    }
}

class MaterialIconTheme final : public freeide::plugins::IconTheme {
public:
    explicit MaterialIconTheme(const huxerui::pluginkit::PluginContext& context)
        : map_(Raw(context.Resources(), "icon-theme.map").ReadString()) {
        const auto packed = Raw(context.Resources(), "icon-images.bin").ReadBytes();
        std::span<const std::byte> remaining(packed);
        if (remaining.size() < 8 || std::string_view(reinterpret_cast<const char*>(remaining.data()), 4) != "FIM1") {
            throw std::invalid_argument("Invalid Material icon archive");
        }
        remaining = remaining.subspan(4);
        const auto read_size = [&remaining] {
            if (remaining.size() < 4) throw std::invalid_argument("Truncated Material icon archive");
            std::uint32_t size = 0;
            for (unsigned i = 0; i < 4; ++i) size |= std::to_integer<std::uint32_t>(remaining[i]) << (i * 8);
            remaining = remaining.subspan(4);
            return size;
        };
        const auto count = read_size();
        if (count != map_.AssetPaths().size()) throw std::invalid_argument("Material icon count mismatch");
        icons_.reserve(count);
        for (const auto& path : map_.AssetPaths()) {
            const auto size = read_size();
            if (size > remaining.size() || size > 128 * 1024) throw std::invalid_argument("Invalid Material icon size");
            const auto image = remaining.first(size);
            auto bytes = huxerui::Bytes(image.begin(), image.end());
            CheckPng(bytes, path);
            icons_.push_back({std::move(bytes), {}});
            remaining = remaining.subspan(size);
        }
        if (!remaining.empty()) throw std::invalid_argument("Unexpected data in Material icon archive");
    }

    std::optional<huxerui::ImageAsset> Resolve(const freeide::plugins::IconRequest& request) override {
        const auto index = map_.Resolve(request.name, request.relative_path, request.language,
            request.folder, request.expanded, request.root, request.light);
        const std::lock_guard lock(cache_mutex_);
        auto& icon = icons_[index];
        // Resolve only touches memory, including the first request for an icon.
        if (!icon.image.HasValue()) {
            icon.image = huxerui::ImageAsset::FromEncoded(std::move(icon.bytes), icon_scale);
        }
        return icon.image;
    }

private:
    struct Icon {
        huxerui::Bytes bytes;
        huxerui::ImageAsset image;
    };

    const material_icon::IconMap map_;
    std::vector<Icon> icons_;
    std::mutex cache_mutex_;
};

} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr,
    huxerui::pluginkit::BindExtension<freeide::plugins::IconTheme, MaterialIconTheme>(freeide::plugins::IconThemes))
