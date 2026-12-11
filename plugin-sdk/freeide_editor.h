#pragma once

#include "freeide_contract_identity.h"
#include "freeide_status_bar.h"
#include <string_view>
#include <huxerui/event.h>
#include <memory>
#include <optional>
#include <string>

namespace freeide::plugins {

// Coordinates are zero-based logical lines and UTF-16 columns, never UTF-8 byte offsets.
struct EditorPosition {
    std::size_t line = 0;
    std::size_t column = 0;
    bool operator==(const EditorPosition&) const = default;
};
struct EditorRange {
    EditorPosition start;
    EditorPosition end;
    bool operator==(const EditorRange&) const = default;
};

// UI-thread-only host facade. Retaining this object never pins an editor mount or plugin.
// After detachment all queries are inert and edits return false.
class EditorSession {
public:
    virtual ~EditorSession() = default;
    virtual bool Alive() const = 0;
    virtual bool ReadOnly() const = 0;
    virtual std::string Text() const = 0;
    virtual std::string Line(std::size_t index) const = 0;
    virtual std::size_t LineCount() const = 0;
    virtual EditorPosition Cursor() const = 0;
    virtual bool Move(EditorPosition position) = 0;
    virtual std::optional<EditorRange> Selection() const = 0;
    virtual bool Select(EditorRange range) = 0;
    virtual bool Replace(EditorRange range, std::string text) = 0;
    virtual bool Undo() = 0;
    virtual bool Redo() = 0;
    virtual bool Copy() = 0;
    virtual bool Paste() = 0;
    virtual bool IsComposing() const = 0;
    virtual bool CancelComposition() = 0;
    // Controls native typing/IME only. Plugin/controller commands remain available.
    virtual bool SetTextInputEnabled(bool enabled) = 0;
    virtual bool PublishStatus(StatusItem item) = 0;
    virtual bool RemoveStatus(std::string_view id) = 0;
};

// One instance per editor mount, not per process. Handles and callbacks stay pinned
// until Detach finishes; the session becomes inert before Detach is called.
class EditorExtension {
public:
    virtual ~EditorExtension() = default;
    virtual void Attach(std::shared_ptr<EditorSession> session) = 0;
    virtual bool HandleKey(const huxerui::KeyEvent& event) = 0;
    virtual std::string Status() const = 0;
    virtual void Detach() noexcept = 0;
};
inline constexpr huxerui::pluginkit::ExtensionPoint<EditorExtension> EditorExtensions{"freeide.editor-extensions"};

} // namespace freeide::plugins

namespace huxerui::pluginkit {
template<> struct Contract<freeide::plugins::EditorExtension> {
    // v3 appends popup actions to StatusItem, changing the layout passed through
    // EditorSession. v2 binaries must be rebuilt; old source aggregates still work.
    static constexpr ContractInfo Info{"freeide.editor-extension", 3,
        "4fae45dfe13c6d5bef1781df4d98dff66714969dab0832f16ae439899257930e"};
};
static_assert(freeide::plugins::detail::ValidContract(freeide::plugins::EditorExtensions.id,
    Contract<freeide::plugins::EditorExtension>::Info));
} // namespace huxerui::pluginkit
