#pragma once

#include "freeide_contract_identity.h"
#include <huxerui/view.h>

#include <functional>
#include <memory>

namespace freeide::plugins {

/// The preferred side of the FreeIDE workbench.
enum class SidePanelSide { Left, Right, Bottom };

/// Host callbacks provided to mounted side-panel plugins via UseEnvironment<SidePanelHost>().
struct SidePanelHost {
  std::shared_ptr<const std::function<void()>> close;

  static SidePanelHost Default() { return {}; }
  bool operator==(const SidePanelHost& other) const { return close == other.close; }
};

class SidePanel {
public:
    virtual ~SidePanel() = default;

    // Called on the UI thread when the host mounts the panel. Keep per-mount state here or in the view.
    // The host retains the extension until the returned view and its callbacks have been detached.
    virtual huxerui::View Content() = 0;
};

// Each manifest entry declares an id (unique within the package), a title, a side ("left", "right", or "bottom"),
// and an optional icon hint. FreeIDE uses a default glyph when it does not recognize the hint.
inline constexpr huxerui::pluginkit::ExtensionPoint<SidePanel> SidePanels{"freeide.side-panels"};

} // namespace freeide::plugins

namespace huxerui::pluginkit {

// In-process C++ contract. Update the version and fingerprint for incompatible changes.
template<>
struct Contract<freeide::plugins::SidePanel> {
    static constexpr ContractInfo Info{"freeide.side-panel", 1,
        "1202cabaf4aa0e4795e29f920d94fbe7b652cd2fb8377474e61a787ffdf36800"};
};

static_assert(freeide::plugins::detail::ValidContract(freeide::plugins::SidePanels.id,
    Contract<freeide::plugins::SidePanel>::Info), "Invalid FreeIDE side panel contract");

} // namespace huxerui::pluginkit
