#pragma once

// WS-225 (b): vista general de medidores del Rack («Todos»). Cabecera («N canales · K saturaron» y «Borrar picos») y,
// debajo, una rejilla de fichas pequeñas (luz de pico, medidores de entrada y salida, número, nombre corto, «M» o «S»)
// con desplazamiento vertical. Sin faders ni botones de mezcla: se mira y se salta. Sólo pinta lo que le da RackView;
// la lógica vive en `rack/OverviewLogic`. Cada ficha es un componente propio (nombre accesible y toque), y sólo se
// repinta la que cambia.

#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/rack/OverviewLogic.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
/// Lo que pinta una ficha.
struct TileData
{
    MeterLevels in;
    MeterLevels out;
    bool held = false; ///< la luz de pico está encendida (retenida)
    bool mute = false;
    bool solo = false;
    bool active = true;

    friend bool operator==(const TileData&, const TileData&) = default;
};

class OverviewTileView : public WsComponent
{
public:
    explicit OverviewTileView(OverviewTile tile) : tile_(std::move(tile))
    {
        setWantsKeyboardFocus(true);
    }
    [[nodiscard]] const OverviewTile& tile() const noexcept
    {
        return tile_;
    }
    [[nodiscard]] const TileData& data() const noexcept
    {
        return data_;
    }
    /// true si cambió lo que se ve (y se repinta).
    bool setData(const TileData& data);
    std::function<void(ChannelId)> onTap;
    /// Lo que hace un toque (lo usan los tests y el teclado).
    void tap();

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    void refreshTitle();

    OverviewTile tile_;
    TileData data_;
    bool pressed_ = false;
};

class OverviewView : public WsComponent
{
public:
    OverviewView();

    /// Reconstruye las fichas si cambió la lista (ids, números, nombres o tipo); si no, no hace nada.
    void setTiles(std::vector<OverviewTile> tiles);
    [[nodiscard]] int tileCount() const noexcept
    {
        return static_cast<int>(views_.size());
    }
    [[nodiscard]] OverviewTileView* tileView(int index) noexcept
    {
        return index >= 0 && index < tileCount() ? views_[static_cast<std::size_t>(index)].get() : nullptr;
    }
    [[nodiscard]] OverviewTileView* tileView(ChannelId id) noexcept;
    /// Cabecera: cuántos canales hay y cuántos han saturado. Con 0 retenidos «Borrar picos» se atenúa.
    void setHeading(int channels, int saturated);
    [[nodiscard]] const juce::String& heading() const noexcept
    {
        return heading_;
    }
    [[nodiscard]] WsButton& clearButton() noexcept
    {
        return clear_;
    }
    [[nodiscard]] juce::Viewport& listViewport() noexcept
    {
        return list_;
    }
    [[nodiscard]] const OverviewLayout& layout() const noexcept
    {
        return layout_;
    }

    std::function<void(ChannelId)> onTile;
    std::function<void()> onClearPeaks;

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void rebuildLayout();

    class Holder : public juce::Component
    {
    };

    std::vector<OverviewTile> tiles_;
    std::vector<std::unique_ptr<OverviewTileView>> views_;
    WsButton clear_{tr("app.overview.clear")};
    juce::Viewport list_;
    Holder holder_;
    juce::String heading_;
    int saturated_ = 0;
    OverviewLayout layout_;
};
} // namespace backlinedsp::ui
