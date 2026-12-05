#pragma once

// Panel de emparejamiento de tablets (WS-037 b): el interruptor "Permitir tablets en la red local", la dirección del
// remoto web, el código QR con `http://<ip>:<puerto>/?token=<token>` y el aviso de seguridad. Mismo patrón que el panel
// de cierre y la paleta de AppShell: un velo que intercepta el ratón y una caja propia, sin diálogos modales del
// sistema. No habla con el motor: pinta una PairingView (lógica pura en rack/PairingLogic.h) y avisa de lo que el
// usuario toca; AppShell lo conecta con ProtocolRackSource::setLan y con el token de engine.json.

#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/PairingLogic.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
class PairingPanel final : public WsComponent
{
public:
    PairingPanel();
    ~PairingPanel() override;

    /// Lo que se pinta ahora. Sólo repinta y recoloca si cambió algo.
    void setView(const PairingView& view);
    [[nodiscard]] const PairingView& view() const noexcept
    {
        return view_;
    }

    /// El interruptor: true = abrir la red local, false = cerrarla. No hace nada por sí solo.
    std::function<void(bool)> onToggleLan;
    /// Se eligió otra dirección de la lista (índice en `view().addresses`).
    std::function<void(std::size_t)> onSelectAddress;
    std::function<void()> onToggleToken;
    std::function<void()> onClose;

    // --- para las pruebas y las capturas --------------------------------------------------------------------------
    WsButton& toggleButton() noexcept
    {
        return toggle_;
    }
    WsButton& closeButton() noexcept
    {
        return close_;
    }
    WsButton& tokenButton() noexcept
    {
        return token_;
    }
    WsButton* addressButton(std::size_t index) noexcept
    {
        return index < addressButtons_.size() ? addressButtons_[index].get() : nullptr;
    }
    /// Matriz del QR que se dibuja ahora (nullopt si la vista no lleva QR).
    [[nodiscard]] const std::optional<QrMatrix>& qr() const noexcept
    {
        return qr_;
    }
    [[nodiscard]] juce::Rectangle<int> box() const noexcept
    {
        return box_;
    }
    [[nodiscard]] juce::Rectangle<int> qrArea() const noexcept
    {
        return qrArea_;
    }
    [[nodiscard]] juce::Rectangle<int> urlArea() const noexcept
    {
        return urlArea_;
    }

    /// WS-160 (H2): rectángulo (en coordenadas de la ventana) por el que el velo deja pasar el ratón y el dedo y que no
    /// oscurece: el botón PÁNICO, que funciona siempre.
    void setPassHole(juce::Rectangle<int> hole)
    {
        if (hole == hole_)
            return;
        hole_ = hole;
        repaint();
    }
    bool hitTest(int x, int y) override
    {
        return !hole_.contains(x, y) && juce::Component::hitTest(x, y);
    }

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    void rebuildAddressButtons();

    PairingView view_;
    std::optional<QrMatrix> qr_;
    std::string qrFor_; ///< carga útil con la que se calculó `qr_`
    WsButton close_;
    WsButton toggle_;
    WsButton token_;
    std::vector<std::unique_ptr<WsButton>> addressButtons_;
    juce::Rectangle<int> box_, titleArea_, statusArea_, qrArea_, urlArea_, tokenArea_, detailArea_, warningArea_,
        footArea_, hole_;
};
} // namespace backlinedsp::ui
