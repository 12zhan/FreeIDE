#include <freeide_file_handler.h>
#include <huxerui/pluginkit/plugin.h>

#include <string_view>

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Build with the configuration and C++ ABI of the published FreeIDE plugin SDK");

namespace {

class NoteHandler final : public freeide::plugins::FileHandler {
public:
    std::optional<std::string> OpenText(const std::string&, const std::string& bytes) override {
        constexpr std::string_view lf_header = "FreeIDE Note v1\n";
        constexpr std::string_view crlf_header = "FreeIDE Note v1\r\n";
        if (bytes.starts_with(lf_header)) return bytes.substr(lf_header.size());
        if (bytes.starts_with(crlf_header)) return bytes.substr(crlf_header.size());
        return std::nullopt;
    }
};

} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr,
    huxerui::pluginkit::BindExtension<freeide::plugins::FileHandler, NoteHandler>(freeide::plugins::FileHandlers))
