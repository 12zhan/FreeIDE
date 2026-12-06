#include "git_history.h"

#include <git2.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace git_history {
namespace {

template<class T, void (*Free)(T*)>
using GitPtr = std::unique_ptr<T, decltype(Free)>;

struct GitRuntime {
    int status = git_libgit2_init();

    ~GitRuntime() {
        if (status >= 0) git_libgit2_shutdown();
    }
};

History failure(std::string message) {
    History history;
    history.error = std::move(message);
    return history;
}

// Git permits legacy encodings and malformed byte sequences in metadata.
// Keep display text bounded and replace invalid UTF-8 without splitting code points.
std::string display_text(const char* text, std::size_t max_bytes) {
    constexpr std::string_view replacement = "\xef\xbf\xbd";
    constexpr std::string_view ellipsis = "\xe2\x80\xa6";
    std::string result;
    if (!text) return result;
    std::size_t ellipsis_at = 0;
    while (*text) {
        const auto lead = static_cast<unsigned char>(*text);
        std::size_t size = 0;
        if (lead < 0x80) size = 1;
        else if (lead >= 0xc2 && lead <= 0xdf) size = 2;
        else if (lead >= 0xe0 && lead <= 0xef) size = 3;
        else if (lead >= 0xf0 && lead <= 0xf4) size = 4;

        bool valid = size != 0;
        for (std::size_t i = 1; i < size; ++i) {
            const auto next = static_cast<unsigned char>(text[i]);
            if (next < 0x80 || next > 0xbf || (i == 1 && (
                    (lead == 0xe0 && next < 0xa0) || (lead == 0xed && next > 0x9f) ||
                    (lead == 0xf0 && next < 0x90) || (lead == 0xf4 && next > 0x8f)))) {
                valid = false;
                break;
            }
        }

        const std::string_view unit = valid ? std::string_view(text, size) : replacement;
        if (result.size() + unit.size() > max_bytes) {
            result.resize(ellipsis_at);
            result += ellipsis;
            break;
        }
        result += unit;
        if (result.size() + ellipsis.size() <= max_bytes) ellipsis_at = result.size();
        text += valid ? size : 1;
    }
    return result;
}

History git_failure(std::string message) {
    if (const auto* error = git_error_last(); error && error->message && *error->message) {
        message += ": ";
        message += display_text(error->message, 2048);
    }
    return failure(std::move(message));
}

std::string oid_string(const git_oid* id) {
    char hex[GIT_OID_MAX_HEXSIZE + 1]{};
    return git_oid_tostr(hex, sizeof(hex), id);
}

class Graph {
public:
    void append(Row& row, const git_commit* commit) {
        const auto incoming = find_lane(row.id);
        unsigned int active = 0;
        for (std::size_t lane = 0; lane < lanes_.size(); ++lane) {
            if (lanes_[lane] && lane != incoming) {
                row.edges.push_back({lane, lane, lanes_[lane]->color, EdgeKind::Pass});
                ++active;
            }
        }

        if (incoming) {
            row.lane = *incoming;
            row.color = lanes_[*incoming]->color;
            row.edges.push_back({row.lane, row.lane, row.color, EdgeKind::Incoming});
            lanes_[*incoming].reset();
        } else {
            row.lane = free_lane();
            row.color = free_color();
        }
        width_ = std::max(width_, row.lane + 1);

        // Keep existing lane coordinates fixed, even when another lane terminates.
        // Continue the first parent in the node's lane unless it already has one.
        const auto parent_count = git_commit_parentcount(commit);
        if (parent_count > max_lanes) truncated_ = true;
        std::vector<std::size_t> drawn_parents;
        for (unsigned int i = 0; i < std::min(parent_count, max_lanes); ++i) {
            auto parent = oid_string(git_commit_parent_id(commit, i));
            auto target = find_lane(parent);
            if (!target) {
                target = i == 0 ? row.lane : free_lane();
                // Leave one display lane available for a disconnected commit.
                if (active >= max_lanes - 1 || *target >= max_lanes) {
                    truncated_ = true;
                    continue;
                }
                const auto color = i == 0 ? row.color : free_color(row.color);
                if (*target == lanes_.size()) lanes_.emplace_back();
                lanes_[*target] = Lane{std::move(parent), color};
                ++active;
            }
            // A hand-built commit can repeat the same parent OID.
            if (std::find(drawn_parents.begin(), drawn_parents.end(), *target) == drawn_parents.end()) {
                row.edges.push_back({row.lane, *target, lanes_[*target]->color, EdgeKind::Parent});
                drawn_parents.push_back(*target);
            }
        }

        width_ = std::max(width_, lanes_.size());
        while (!lanes_.empty() && !lanes_.back()) lanes_.pop_back();
    }

    std::size_t width() const { return width_; }
    bool truncated() const { return truncated_; }

private:
    static constexpr unsigned int max_lanes = 32;

    struct Lane {
        std::string target;
        std::size_t color;
    };

    std::optional<std::size_t> find_lane(std::string_view id) const {
        for (std::size_t i = 0; i < lanes_.size(); ++i) {
            if (lanes_[i] && lanes_[i]->target == id) return i;
        }
        return std::nullopt;
    }

    std::size_t free_lane() const {
        const auto it = std::find(lanes_.begin(), lanes_.end(), std::nullopt);
        return static_cast<std::size_t>(it - lanes_.begin());
    }

    std::size_t free_color(std::optional<std::size_t> reserved = std::nullopt) const {
        for (std::size_t color = 0;; ++color) {
            if (color == reserved) continue;
            const auto used = std::any_of(lanes_.begin(), lanes_.end(), [color](const auto& lane) {
                return lane && lane->color == color;
            });
            if (!used) return color;
        }
    }

    std::vector<std::optional<Lane>> lanes_;
    std::size_t width_ = 0;
    bool truncated_ = false;
};

} // namespace

History load(const std::filesystem::path& path, std::size_t limit) {
    if (path.empty()) return failure("Select a local folder to view Git history.");
    std::error_code path_error;
    if (!std::filesystem::is_directory(path, path_error)) {
        if (path_error && path_error != std::errc::no_such_file_or_directory) {
            return failure("Cannot access the Git history folder: " + display_text(path_error.message().c_str(), 512));
        }
        return failure("The Git history folder does not exist or is not a directory.");
    }

    const GitRuntime runtime;
    if (runtime.status < 0) return git_failure("Cannot initialize Git history");

    // libgit2 accepts UTF-8 paths, including on Windows. The environment-based
    // open mode could redirect a query away from the selected path.
    const auto utf8 = path.u8string();
    git_repository* opened = nullptr;
    const auto open_status = git_repository_open_ext(&opened, reinterpret_cast<const char*>(utf8.c_str()),
                                                     GIT_REPOSITORY_OPEN_NO_SEARCH, nullptr);
    const GitPtr<git_repository, git_repository_free> repo(opened, git_repository_free);
    if (open_status == GIT_ENOTFOUND) return failure("No Git repository was found for this folder.");
    if (open_status < 0) return git_failure("Cannot open the Git repository");

    git_revwalk* walker = nullptr;
    const auto walk_status = git_revwalk_new(&walker, repo.get());
    const GitPtr<git_revwalk, git_revwalk_free> walk(walker, git_revwalk_free);
    if (walk_status < 0 || git_revwalk_sorting(walk.get(), GIT_SORT_TOPOLOGICAL | GIT_SORT_TIME) < 0) {
        return git_failure("Cannot start reading Git history");
    }

    History history;
    std::unordered_map<std::string, std::vector<Ref>> refs;
    const auto add_ref = [&](const git_oid* target, std::string name, RefKind kind) {
        auto [entry, inserted] = refs.try_emplace(oid_string(target));
        if (inserted && git_revwalk_push(walk.get(), target) < 0) return false;
        entry->second.push_back({std::move(name), kind});
        return true;
    };

    git_reference* raw_head = nullptr;
    const auto head_status = git_reference_lookup(&raw_head, repo.get(), "HEAD");
    const GitPtr<git_reference, git_reference_free> head(raw_head, git_reference_free);
    if (head_status < 0) return git_failure("Cannot read Git HEAD");
    constexpr std::string_view local_prefix = "refs/heads/";
    if (const auto* symbolic = git_reference_symbolic_target(head.get())) {
        const std::string_view name = symbolic;
        if (name.starts_with(local_prefix)) history.head_branch = display_text(symbolic + local_prefix.size(), 512);
    }

    git_reference* raw_resolved_head = nullptr;
    const auto resolve_status = git_reference_resolve(&raw_resolved_head, head.get());
    const GitPtr<git_reference, git_reference_free> resolved_head(raw_resolved_head, git_reference_free);
    if (resolve_status == 0) {
        if (!add_ref(git_reference_target(resolved_head.get()), "HEAD", RefKind::Head)) {
            return git_failure("Cannot read the commit referenced by Git HEAD");
        }
    } else if (resolve_status != GIT_ENOTFOUND || !git_reference_symbolic_target(head.get())) {
        return git_failure("Cannot resolve Git HEAD");
    }

    git_branch_iterator* raw_iterator = nullptr;
    const auto iterator_status = git_branch_iterator_new(&raw_iterator, repo.get(), GIT_BRANCH_ALL);
    const GitPtr<git_branch_iterator, git_branch_iterator_free> iterator(raw_iterator, git_branch_iterator_free);
    if (iterator_status < 0) return git_failure("Cannot list Git branches");
    while (true) {
        git_reference* raw_branch = nullptr;
        git_branch_t type{};
        const auto status = git_branch_next(&raw_branch, &type, iterator.get());
        const GitPtr<git_reference, git_reference_free> branch(raw_branch, git_reference_free);
        if (status == GIT_ITEROVER) break;
        if (status < 0) return git_failure("Cannot list Git branches");

        const char* name = nullptr;
        if (git_branch_name(&name, branch.get()) < 0) return git_failure("Cannot read a Git branch name");
        const auto kind = type == GIT_BRANCH_LOCAL ? RefKind::Local : RefKind::Remote;
        const auto label = display_text(name, 512);
        const auto* target = git_reference_target(branch.get());
        if (target) {
            if (!add_ref(target, label, kind)) return git_failure("Cannot read the commit referenced by " + label);
            continue;
        }

        git_reference* raw_resolved = nullptr;
        const auto resolved_status = git_reference_resolve(&raw_resolved, branch.get());
        const GitPtr<git_reference, git_reference_free> resolved(raw_resolved, git_reference_free);
        // A remote's symbolic default branch may outlive the remote-tracking ref.
        if (resolved_status == GIT_ENOTFOUND && kind == RefKind::Remote) continue;
        if (resolved_status < 0) return git_failure("Cannot resolve Git branch " + label);
        if (!add_ref(git_reference_target(resolved.get()), label, kind)) {
            return git_failure("Cannot read the commit referenced by " + label);
        }
    }

    if (refs.empty()) {
        history.empty_reason = "This Git repository has no commits on HEAD or any branch yet.";
        return history;
    }

    Graph graph;
    while (true) {
        git_oid id{};
        const auto status = git_revwalk_next(&id, walk.get());
        if (status == GIT_ITEROVER) break;
        if (status < 0) return git_failure("Cannot read Git history");
        if (history.rows.size() == limit) {
            history.truncated = true;
            if (history.rows.empty()) history.empty_reason = "The Git history display limit is zero.";
            break;
        }

        git_commit* raw_commit = nullptr;
        const auto commit_status = git_commit_lookup(&raw_commit, repo.get(), &id);
        const GitPtr<git_commit, git_commit_free> commit(raw_commit, git_commit_free);
        if (commit_status < 0) return git_failure("Cannot read Git commit " + oid_string(&id));

        Row row;
        row.id = oid_string(&id);
        row.summary = display_text(git_commit_summary(commit.get()), 1024);
        row.message = display_text(git_commit_message(commit.get()), 16 * 1024);
        if (const auto* author = git_commit_author(commit.get())) {
            row.author = display_text(author->name, 512);
            row.author_email = display_text(author->email, 512);
            row.author_time = author->when.time;
            row.author_offset_minutes = author->when.offset;
        }
        if (const auto it = refs.find(row.id); it != refs.end()) {
            row.refs = std::move(it->second);
            std::sort(row.refs.begin(), row.refs.end(), [](const Ref& a, const Ref& b) {
                if (a.kind != b.kind) return a.kind < b.kind;
                return a.name < b.name;
            });
        }
        graph.append(row, commit.get());
        history.rows.push_back(std::move(row));
    }
    history.lane_count = graph.width();
    history.graph_truncated = graph.truncated();
    return history;
}

} // namespace git_history
