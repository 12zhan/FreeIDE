#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/text.h>
#include <huxerui/color.h>

namespace folio {

/// Foreground color for a half-open UTF-16 range in source text.
struct SyntaxHighlight {
  huxerui::TextRange range;
  huxerui::Color foreground;
};

/// Computes foreground colors for UTF-8 code, its canonical language ID, and the resolved background.
/// Called on the UI thread during layout. Returns ordered, nonoverlapping ranges with endpoints on Unicode
/// scalar boundaries. Gaps use the editor's code foreground. An empty result displays plain text.
using SyntaxHighlighter = std::function<std::vector<SyntaxHighlight>(std::string_view code, std::string_view language,
                                                                     huxerui::Color background)>;

/// A language available in the syntax menu and understood by the highlighter.
struct SyntaxLanguage {
  std::string id;                  ///< Unique lowercase identifier, such as "python". "text" is reserved.
  std::string label;               ///< Display name.
  std::vector<std::string> aliases; ///< Lowercase alternative identifiers recognized as the language.
};

/// Catalog and highlighter for built-in syntaxes. Plain text is always available.
struct SyntaxPresentation {
  /// Menu order. Each ID and alias identifies one language within the catalog.
  std::vector<SyntaxLanguage> languages;
  /// Optional syntax coloring. An empty function displays uncolored code.
  SyntaxHighlighter highlight;
};

/// Returns the built-in SweetLine catalog and highlighter with process lifetime.
/// The built-in highlighter returns plain text for unknown languages, blocks over 64 KiB,
/// and lines over 2048 UTF-8 bytes.
const SyntaxPresentation& DefaultSyntaxPresentation();

/// Compiles a standalone SweetLine JSON grammar. The result can be shared across threads.
/// Invalid grammars raise std::invalid_argument.
SyntaxHighlighter CompileSyntaxHighlighter(std::string grammar, std::string name);

} // namespace folio
