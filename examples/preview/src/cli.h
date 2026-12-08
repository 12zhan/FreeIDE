#pragma once

#include <iosfwd>
#include <optional>

namespace folio {

/// Handles FreeIDE CLI commands before GUI startup. Arguments are UTF-8.
/// Returns an exit code when the CLI handled the invocation, or std::nullopt to launch the GUI.
std::optional<int> TryHandleCli(int argc, const char* const* argv, std::ostream& out, std::ostream& err);

/// Convenience entry helper for desktop main(int argc, char* argv[]).
std::optional<int> RunCliIfRequested(int argc, const char* const* argv);

} // namespace folio
