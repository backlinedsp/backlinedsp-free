#pragma once

// WS-353 (c, pieza de core/ui): el contenedor de las capas aportadas por extensiones (`LayerContribution`). Genérico:
// no sabe qué función aporta la capa. Se comporta como Ajustes: ocupa el espacio bajo la barra superior, tiene una
// cabecera con el título y «Cerrar», Esc la cierra, el cuerpo es el `ExtensionView` de la extensión dentro de un
// Viewport (reparto con `layoutFor`, `requestLayout`, `shownChanged`, `handleChange`, `tick`) y con la extensión en
// `Locked` (sin `readOnlyWhenLocked`) el cuerpo es la tarjeta de `LockInfo` en lugar de la vista. Los botones propios
// de la capa (copiar, repetir…) los pone la vista de la extensión, no este contenedor. Sólo la crea y la aloja la
// shell.
// @thread main @owner AppShell @blocking no

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::ui::ext
{
class ExtensionLayerHost : public DesignComponent
{
public:
    ExtensionLayerHost();
    ~ExtensionLayerHost() override;

    /// Abre la capa `layer` (ya resuelta por el registro): crea su vista (salvo `Locked` sin `readOnlyWhenLocked`) y la
    /// pone a la vista. false si no se pudo crear la vista (`create` vacío o devolvió nullptr): queda cerrada.
    bool open(const Resolved<LayerContribution>& layer, ExtensionContext& context);
    /// Oculta la capa al instante (`isOpen()` ya es falso) y avisa `shownChanged(false)`, pero la vista NO se destruye
    /// aquí: pasa a una lista de retiradas que se vacía en el siguiente ciclo del hilo de mensajes. Así un botón de la
    /// propia vista puede cerrar la capa, abrir otra o ir a un canal y seguir usando sus miembros al volver. Reabrir la
    /// misma capa antes de esa destrucción crea una vista nueva. Idempotente.
    void close();
    [[nodiscard]] bool isOpen() const noexcept
    {
        return open_;
    }
    /// La capa abierta se puede abrir con SHOW (`LayerContribution::readOnlyInShow`); false si está cerrada.
    [[nodiscard]] bool readOnlyInShow() const noexcept
    {
        return open_ && readOnlyInShow_;
    }
    /// Vistas ya retiradas que esperan a destruirse fuera del callback que cerró la capa (las pruebas lo miran).
    [[nodiscard]] std::size_t pendingDestructions() const noexcept
    {
        return retired_.size();
    }
    [[nodiscard]] const std::string& layerId() const noexcept
    {
        return layerId_;
    }
    /// La vista de la extensión (nullptr si está cerrada o enseña la tarjeta de bloqueo).
    [[nodiscard]] ExtensionView* view() noexcept
    {
        return view_.get();
    }
    /// La disponibilidad cambió con la capa abierta (la extensión pasó a `Locked` o volvió a `Available`).
    void setAvailability(const Resolved<LayerContribution>& layer, ExtensionContext& context);
    [[nodiscard]] bool showsLockCard() const noexcept
    {
        return lockShown_;
    }
    /// Lo que cambió en la fuente (sólo si está abierta) y el reloj de 1 s (`nowMs` de la shell; se limita a 1 s).
    void handleChange(const RackChange& change);
    void tick(std::int64_t nowMs);
    /// Repite el reparto de la cabecera y del cuerpo con el tamaño actual.
    void relayout();
    [[nodiscard]] juce::Rectangle<int> headerBounds() const noexcept
    {
        return header_;
    }
    /// Zona de «?» de la cabecera (pruebas): no debe cubrir «Cerrar».
    [[nodiscard]] juce::Component& titleHelpZone() noexcept
    {
        return titleZone_;
    }
    [[nodiscard]] IconButton& closeButton() noexcept
    {
        return close_;
    }
    [[nodiscard]] IconButton& lockButton() noexcept
    {
        return lockButton_;
    }
    [[nodiscard]] juce::String title() const
    {
        return title_;
    }
    [[nodiscard]] const LockInfo& lockInfo() const noexcept
    {
        return lock_;
    }

    /// El usuario cerró la capa (botón o Esc). La shell la cierra y devuelve el foco.
    std::function<void()> onCloseRequested;
    /// Botón de la tarjeta de bloqueo (recibe `LockInfo::actionId`).
    std::function<void(const std::string&)> onLockAction;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    void styleChanged() override;

private:
    void retire(std::unique_ptr<ExtensionView> view);
    void applyLock(const Resolved<LayerContribution>& layer, ExtensionContext& context);
    void layoutBody();

    bool open_ = false;
    bool lockShown_ = false;
    std::string layerId_;
    juce::String title_;
    LockInfo lock_;
    std::function<std::unique_ptr<ExtensionView>(ExtensionContext&)> create_;
    bool readOnlyWhenLocked_ = false;
    bool readOnlyInShow_ = true;
    std::vector<std::unique_ptr<ExtensionView>> retired_;
    std::shared_ptr<int> life_ = std::make_shared<int>(0); // testigo de vida de la destrucción diferida
    std::unique_ptr<ExtensionView> view_;
    juce::Viewport viewport_;
    HelpZone titleZone_{"layer.title"}; ///< «?» de la cabecera: la ayuda de `LayerContribution::helpId`
    IconButton close_;
    IconButton lockButton_;
    juce::Rectangle<int> header_, body_, lockCard_;
    juce::TextLayout lockTitleLayout_, lockReasonLayout_;
    std::int64_t lastTickMs_ = 0;
    bool inLayout_ = false;
};
} // namespace backlinedsp::ui::ext
