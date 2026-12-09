#include "syntax_highlight.h"

#include <algorithm>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

#include <sweetline/highlight.h>

namespace folio {
namespace {

struct SyntaxProfile {
  struct {
    std::string_view id;
    std::string_view label;
  } language;
  std::string_view syntax;
};

#include "freeide_syntax_profiles.inc"

bool FitsAnalysisBudget(std::string_view code) {
  if (code.size() > 64 * 1024) {
    return false;
  }
  while (!code.empty()) {
    const auto end = code.find('\n');
    if (std::min(end, code.size()) > 2048) {
      return false;
    }
    if (end == code.npos) {
      break;
    }
    code.remove_prefix(end + 1);
  }
  return true;
}

std::optional<huxerui::Color> TokenColor(std::string_view name, bool dark) {
  using huxerui::Color;
  if (name == "keyword" || name == "preprocessor" || name == "macro") {
    return dark ? Color::Rgb(218, 178, 255) : Color::Rgb(105, 48, 149);
  }
  if (name == "string" || name == "character" || name == "escape") {
    return dark ? Color::Rgb(164, 214, 162) : Color::Rgb(36, 104, 54);
  }
  if (name == "number" || name == "constant") {
    return dark ? Color::Rgb(255, 193, 137) : Color::Rgb(151, 64, 15);
  }
  if (name == "comment") {
    return dark ? Color::Rgb(166, 174, 186) : Color::Rgb(88, 98, 113);
  }
  if (name == "class" || name == "type" || name == "annotation" || name == "function" ||
      name == "builtin" || name == "selector" || name == "url") {
    return dark ? Color::Rgb(143, 204, 251) : Color::Rgb(25, 91, 148);
  }
  return std::nullopt;
}

std::vector<huxerui::TextOffset> Utf16Boundaries(std::string_view code) {
  std::vector<huxerui::TextOffset> offsets;
  offsets.reserve(code.size() + 1);
  huxerui::TextOffset offset = 0;
  for (const unsigned char byte : code) {
    if ((byte & 0xC0) != 0x80) {
      offsets.push_back(offset);
      offset += byte >= 0xF0 ? 2 : 1;
    }
  }
  offsets.push_back(offset);
  return offsets;
}

std::vector<SyntaxHighlight> ExtractHighlights(sweetline::HighlightEngine& engine,
                                               sweetline::TextAnalyzer& analyzer,
                                               std::string_view code, huxerui::Color background) {
  const auto highlighted = analyzer.analyzeText(std::string(code));
  const auto offsets = Utf16Boundaries(code);
  const bool dark = 0.2126F * background.red + 0.7152F * background.green + 0.0722F * background.blue < 0.5F;
  std::vector<SyntaxHighlight> result;
  huxerui::TextOffset end = 0;
  for (const auto& line : highlighted->lines) {
    for (const auto& span : line.spans) {
      const auto first = span.range.start.index;
      const auto last = span.range.end.index;
      if (first >= last || last >= offsets.size() || offsets[first] < end) continue;
      if (const auto color = TokenColor(engine.getStyleName(span.style_id), dark)) {
        end = offsets[last];
        result.push_back({{offsets[first], end}, *color});
      }
    }
  }
  return result;
}

class SweetLineHighlighter {
 public:
  std::vector<SyntaxHighlight> Highlight(std::string_view code, std::string_view language,
                                         huxerui::Color background) {
    if (code.empty() || !FitsAnalysisBudget(code)) {
      return {};
    }
    const auto profile = std::ranges::find_if(profiles, [&](const auto& entry) { return entry.language.id == language; });
    if (profile == std::end(profiles)) {
      return {};
    }

    const std::scoped_lock lock(mutex_);
    auto [entry, inserted] = analyzers_.try_emplace(std::string(language));
    auto& analyzer = entry->second;
    if (inserted) {
      try {
        engine_.compileSyntaxFromJson(std::string(profile->syntax));
        analyzer = engine_.createAnalyzerBySyntaxName(entry->first);
      } catch (const sweetline::SyntaxCompileError&) {
        return {};
      }
    }
    if (!analyzer) {
      return {};
    }

    return ExtractHighlights(engine_, *analyzer, code, background);
  }

 private:
  std::mutex mutex_;
  sweetline::HighlightEngine engine_{sweetline::HighlightConfig{.show_index = true}};
  std::unordered_map<std::string, std::shared_ptr<sweetline::TextAnalyzer>> analyzers_;
};

} // namespace

const SyntaxPresentation& DefaultSyntaxPresentation() {
  static const auto presentation = [] {
    constexpr std::pair<std::string_view, std::string_view> aliases[]{
        {"c++", "cpp"}, {"cc", "cpp"}, {"cxx", "cpp"}, {"c#", "csharp"}, {"cs", "csharp"},
        {"js", "javascript"}, {"ts", "typescript"}, {"py", "python"}, {"kt", "kotlin"}, {"rs", "rust"},
        {"bash", "shell"}, {"sh", "shell"}, {"zsh", "shell"}, {"yml", "yaml"},
    };
    SyntaxPresentation result;
    result.languages.reserve(std::size(profiles));
    for (const auto& profile : profiles) {
      SyntaxLanguage language{std::string(profile.language.id), std::string(profile.language.label)};
      for (const auto& [alias, id] : aliases) {
        if (id == language.id) {
          language.aliases.emplace_back(alias);
        }
      }
      result.languages.push_back(std::move(language));
    }
    result.highlight = [](std::string_view code, std::string_view language, huxerui::Color background) {
      static SweetLineHighlighter highlighter;
      return highlighter.Highlight(code, language, background);
    };
    return result;
  }();
  return presentation;
}

SyntaxHighlighter CompileSyntaxHighlighter(std::string grammar, std::string name) {
  struct CompiledSyntax {
    std::mutex mutex;
    sweetline::HighlightEngine engine{sweetline::HighlightConfig{.show_index = true}};
    std::shared_ptr<sweetline::TextAnalyzer> analyzer;
  };
  auto syntax = std::make_shared<CompiledSyntax>();
  try {
    syntax->engine.compileSyntaxFromJson(grammar);
    syntax->analyzer = syntax->engine.createAnalyzerBySyntaxName(name);
  } catch (const sweetline::SyntaxCompileError& error) {
    throw std::invalid_argument(error.what());
  }
  if (!syntax->analyzer) throw std::invalid_argument("The syntax name does not match the grammar");
  return [syntax = std::move(syntax)](std::string_view code, std::string_view, huxerui::Color background) {
    if (code.empty() || !FitsAnalysisBudget(code)) return std::vector<SyntaxHighlight>{};
    const std::scoped_lock lock(syntax->mutex);
    return ExtractHighlights(syntax->engine, *syntax->analyzer, code, background);
  };
}

} // namespace folio
