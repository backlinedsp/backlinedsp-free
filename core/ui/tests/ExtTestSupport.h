#pragma once

// WS-190 (b): apoyo de las pruebas y capturas del enchufe de la interfaz (ADR-0015, I1). Un contexto de extensión que
// no hace nada (anota lo que le piden) y utilidades para montar en un panel de cortes suelto las pestañas de una
// extensión.

#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <string>
#include <vector>

namespace backlinedsp::ui::testing
{
/// Contexto inerte para las pruebas: no abre nada, anota los avisos y las órdenes que le llegan.
class NullExtensionContext final : public ext::ExtensionContext
{
public:
    explicit NullExtensionContext(IRackSource* source = nullptr) : source_(source)
    {
    }
    IRackSource& source() override
    {
        return *source_;
    }
    [[nodiscard]] bool showMode() const override
    {
        return show;
    }
    [[nodiscard]] bool linkAlive() const override
    {
        return link;
    }
    void showNotice(const ShellNotice& notice, int durationMs) override
    {
        (void)durationMs;
        notices.push_back(notice.text);
    }
    void copyToClipboard(const std::string& utf8, const std::string& statusText) override
    {
        copied.push_back(utf8);
        (void)statusText;
    }
    void openLayer(std::string_view layerId) override
    {
        layers.emplace_back(layerId);
    }
    void openCutsPanel(std::string_view tabId) override
    {
        cutsTabs.emplace_back(tabId);
    }
    void openSettings(std::string_view sectionId) override
    {
        settings.emplace_back(sectionId);
    }
    [[nodiscard]] std::filesystem::path userDataDirectory() const override
    {
        return {};
    }

    bool show = false;
    bool link = true;
    std::vector<std::string> notices, copied, layers, cutsTabs, settings;

private:
    IRackSource* source_ = nullptr;
};

/// Las pestañas de una extensión como las entrega RackView al panel: por la MISMA función de producción
/// (`ext::cutsTabSpecs`), con un registro que no es dueño de la extensión.
inline std::vector<CortesTabSpec> tabSpecsOf(ext::UiExtension& extension, ext::ExtensionContext& context)
{
    ext::ExtensionRegistry registry({std::shared_ptr<ext::UiExtension>(&extension, [](ext::UiExtension*) {})});
    return ext::cutsTabSpecs(registry, context);
}
} // namespace backlinedsp::ui::testing
