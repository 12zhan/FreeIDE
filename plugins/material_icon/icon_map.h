#pragma once

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace material_icon {

class IconMap {
public:
    explicit IconMap(std::string_view source);

    [[nodiscard]] const std::vector<std::string>& AssetPaths() const { return assets_; }
    [[nodiscard]] std::size_t Resolve(std::string_view name, std::string_view path,
        std::string_view language, bool folder, bool expanded, bool root, bool light) const;

private:
    enum class Selector {
        FileName, FileExtension, Language, Folder, FolderOpen, Root, RootOpen,
        DefaultFile, DefaultFolder, DefaultFolderOpen, DefaultRoot, DefaultRootOpen, Count
    };
    using Associations = std::map<std::string, std::size_t, std::less<>>;
    using Selectors = std::array<Associations, static_cast<std::size_t>(Selector::Count)>;

    [[nodiscard]] std::optional<std::size_t> Lookup(Selector selector, std::string_view key, bool light) const;
    [[nodiscard]] std::optional<std::size_t> MatchPath(Selector selector, std::string_view path,
        std::string_view name, bool light) const;

    std::vector<std::string> assets_;
    Selectors normal_;
    Selectors light_;
};

} // namespace material_icon
