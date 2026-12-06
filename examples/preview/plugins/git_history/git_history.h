#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace git_history {

enum class RefKind { Head, Local, Remote };

struct Ref {
    std::string name;
    RefKind kind;
};

// Endpoints within this row. Its bottom is the next row's top.
// Pass: top to bottom. Incoming: top to commit. Parent: commit to bottom.
enum class EdgeKind { Pass, Incoming, Parent };

struct Edge {
    std::size_t from_lane;
    std::size_t to_lane;
    std::size_t color;
    EdgeKind kind;
};

struct Row {
    std::string id;
    std::string summary;
    std::string message;
    std::string author;
    std::string author_email;
    std::int64_t author_time = 0;
    int author_offset_minutes = 0;
    std::vector<Ref> refs;
    std::size_t lane = 0;
    std::size_t color = 0;
    std::vector<Edge> edges;
};

struct History {
    std::vector<Row> rows;
    std::string head_branch;
    std::string error;
    std::string empty_reason;
    std::size_t lane_count = 0;
    bool truncated = false;
    bool graph_truncated = false;
};

// Reads HEAD, local branches and local remote-tracking refs. The path must be
// a worktree root, a .git directory or a bare repository. Color indices are
// stable along a lane and can be mapped into a UI palette. graph_truncated
// signals omitted edges when the graph exceeds the display bounds.
History load(const std::filesystem::path& path, std::size_t limit = 200);

} // namespace git_history
