#include "icon_map.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace material_icon {
namespace {

std::string Fold(std::string_view value) {
    std::string result(value);
    for (char& character : result) {
        if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
        if (character == '\\') character = '/';
    }
    return result;
}

std::string_view BaseName(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// Canonicalize the request lexically. The request never supplies a path to the resource loader.
std::string NormalizePath(std::string_view input) {
    const auto folded = Fold(input);
    std::string result;
    result.reserve(folded.size());
    std::string_view rest(folded);
    while (!rest.empty()) {
        const auto slash = rest.find('/');
        const auto part = rest.substr(0, slash);
        if (part == "..") {
            const auto previous = result.rfind('/');
            result.resize(previous == std::string::npos ? 0 : previous);
        } else if (!part.empty() && part != ".") {
            if (!result.empty()) result += '/';
            result += part;
        }
        if (slash == std::string_view::npos) break;
        rest.remove_prefix(slash + 1);
    }
    return result;
}

bool IsAssetPath(std::string_view path) {
    if (!path.starts_with("icons/") || !path.ends_with(".png")) return false;
    path.remove_prefix(6);
    path.remove_suffix(4);
    return !path.empty() && path != "." && path != ".." &&
        std::ranges::all_of(path, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        });
}

} // namespace

IconMap::IconMap(std::string_view source) {
    if (source.size() > 1024 * 1024) throw std::invalid_argument("Material icon map exceeds size limit");

    std::istringstream lines{std::string(source)};
    std::string line;
    const auto next_line = [&] {
        if (!std::getline(lines, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    if (!next_line() || line != "xide-icon-theme 1") throw std::invalid_argument("Unsupported material icon map");

    constexpr std::array<std::string_view, static_cast<std::size_t>(Selector::Count)> kinds{
        "file-name", "file-ext", "language", "folder", "folder-open", "root", "root-open",
        "default-file", "default-folder", "default-folder-open", "default-root", "default-root-open"
    };
    Associations asset_ids;
    struct Association {
        bool light;
        std::size_t selector;
        std::string key;
        std::string asset_id;
    };
    std::vector<Association> associations;
    std::size_t entries = 0;
    while (next_line()) {
        if (line.empty() || line.front() == '#') continue;
        if (++entries > 32768 || line.size() > 2048) throw std::invalid_argument("Material icon map exceeds entry limits");
        std::istringstream fields(line);
        std::string kind, key, value;
        fields >> kind >> std::ws;
        if (fields.peek() != '"' || !(fields >> std::quoted(key) >> std::ws) ||
            fields.peek() != '"' || !(fields >> std::quoted(value)) || key.empty() || value.empty() ||
            !((fields >> std::ws).eof())) {
            throw std::invalid_argument("Malformed material icon map entry");
        }
        if (kind == "asset") {
            if (!IsAssetPath(value) || !asset_ids.emplace(key, assets_.size()).second || assets_.size() >= 2040) {
                throw std::invalid_argument("Invalid material icon asset");
            }
            assets_.push_back(std::move(value));
            continue;
        }
        std::string_view selector(kind);
        const bool light = selector.starts_with("light-");
        if (light) selector.remove_prefix(6);
        const auto found = std::ranges::find(kinds, selector);
        if (found == kinds.end()) throw std::invalid_argument("Unknown material icon selector");
        associations.push_back({light, static_cast<std::size_t>(found - kinds.begin()), Fold(key), std::move(value)});
    }

    for (auto& entry : associations) {
        const auto asset = asset_ids.find(entry.asset_id);
        if (asset == asset_ids.end()) throw std::invalid_argument("Material icon selector references a missing asset");
        auto& selectors = entry.light ? light_ : normal_;
        if (!selectors[entry.selector].emplace(std::move(entry.key), asset->second).second) {
            throw std::invalid_argument("Duplicate material icon selector");
        }
    }
    for (std::size_t i = static_cast<std::size_t>(Selector::DefaultFile); i < kinds.size(); ++i) {
        if (!normal_[i].contains("*")) throw std::invalid_argument("Missing material icon default");
    }
}

std::optional<std::size_t> IconMap::Lookup(Selector selector, std::string_view key, bool light) const {
    const auto index = static_cast<std::size_t>(selector);
    if (light) {
        if (const auto match = light_[index].find(key); match != light_[index].end()) return match->second;
    }
    if (const auto match = normal_[index].find(key); match != normal_[index].end()) return match->second;
    return std::nullopt;
}

std::optional<std::size_t> IconMap::MatchPath(Selector selector, std::string_view path,
    std::string_view name, bool light) const {
    while (!path.empty()) {
        if (auto match = Lookup(selector, path, light)) return match;
        const auto slash = path.find('/');
        if (slash == std::string_view::npos) break;
        path.remove_prefix(slash + 1);
    }
    if (!name.empty() && name != path) return Lookup(selector, name, light);
    return std::nullopt;
}

std::size_t IconMap::Resolve(std::string_view name, std::string_view path, std::string_view language,
    bool folder, bool expanded, bool root, bool light) const {
    const auto normalized_path = NormalizePath(path.empty() ? name : path);
    const auto normalized_name = NormalizePath(name);
    const auto base = BaseName(normalized_name.empty() ? normalized_path : normalized_name);
    if (folder) {
        if (root) {
            if (auto match = MatchPath(expanded ? Selector::RootOpen : Selector::Root, normalized_path, base, light)) {
                return *match;
            }
        }
        if (auto match = MatchPath(expanded ? Selector::FolderOpen : Selector::Folder, normalized_path, base, light)) {
            return *match;
        }
        const auto fallback = root ? (expanded ? Selector::DefaultRootOpen : Selector::DefaultRoot) :
            (expanded ? Selector::DefaultFolderOpen : Selector::DefaultFolder);
        return Lookup(fallback, "*", light).value();
    }

    if (auto match = MatchPath(Selector::FileName, normalized_path, base, light)) return *match;
    for (auto dot = base.find('.'); dot != std::string_view::npos; dot = base.find('.', dot + 1)) {
        if (auto match = Lookup(Selector::FileExtension, base.substr(dot + 1), light)) return *match;
    }
    if (!language.empty()) {
        if (auto match = Lookup(Selector::Language, Fold(language), light)) return *match;
    }
    return Lookup(Selector::DefaultFile, "*", light).value();
}

} // namespace material_icon
