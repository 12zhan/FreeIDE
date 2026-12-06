#include <freeide_side_panel.h>
#include <huxerui/pluginkit/plugin.h>

#include <cstdint>
#include <string_view>

static_assert(std::string_view(huxerui::pluginkit::detail::CppAbi) == FREEIDE_EXPECTED_PLUGIN_ABI,
              "Build with the configuration and C++ ABI of the published FreeIDE plugin SDK");

namespace {

class CounterPanel final : public freeide::plugins::SidePanel {
public:
    huxerui::View Content() override {
        using namespace huxerui;
        const auto count = count_;
        return Scope([count] {
            return Column {
                Text::Format("Count: {}", count.Get()),
                Button("Add one").OnClick([count] { count = count.Get() + 1; }),
                Button("Reset").OnClick([count] { count = 0; }),
            }.With(Padding(12.0F), Spacing(8.0F), CrossAlign(CrossAxisAlignment::Stretch));
        });
    }

private:
    huxerui::State<std::uint64_t> count_{0};
};

constexpr auto CounterFactory = huxerui::pluginkit::BindExtension<freeide::plugins::SidePanel, CounterPanel>(
    freeide::plugins::SidePanels);

} // namespace

HPK_EXPORT_PLUGIN(nullptr, nullptr, CounterFactory, CounterFactory)
