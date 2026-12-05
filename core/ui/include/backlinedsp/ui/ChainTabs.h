#pragma once

// WS-113: franja de pestañas del panel de edición (estilo SuperRack). A la izquierda un selector de canal compacto
// (botones numerados con la marca de color del canal), después la cadena del canal como pestañas (icono de familia,
// nombre corto, punto de bypass, indicador de ventana flotante; la activa lleva el nombre completo, el formato y el
// ajuste) y, al final, «+» para añadir detrás del activo. Sólo pinta un modelo (`rack/EditPanelLogic.h`) y avisa por
// callbacks; no habla con el motor. Objetivos táctiles de `ctl` (44 px Normal, 56 px Táctil); nada depende del hover.

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
/// Un botón de la franja: pestaña de plugin o botón de canal.
class StripButton : public DesignComponent
{
public:
    enum class Kind : std::uint8_t
    {
        Tab,
        Channel
    };
    StripButton()
    {
        setWantsKeyboardFocus(true);
    }
    void setKind(Kind kind);
    /// Pestaña: nombre (o título completo si es la activa) y modelo.
    void setTab(const PanelTab& tab, const juce::String& text);
    /// Canal: número, nombre (para el lector de pantalla) y color.
    void setChannel(const PanelChannelChoice& channel, bool showName = false);
    [[nodiscard]] Kind kind() const noexcept
    {
        return kind_;
    }
    [[nodiscard]] bool isCurrent() const noexcept
    {
        return current_;
    }
    [[nodiscard]] const juce::String& text() const noexcept
    {
        return text_;
    }
    [[nodiscard]] bool bypassDot() const noexcept
    {
        return bypass_;
    }
    [[nodiscard]] bool floating() const noexcept
    {
        return floating_;
    }
    /// Ancho que pide con el texto completo (icono + nombre + punto + indicador).
    [[nodiscard]] int idealWidth() const;
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    void activate(); ///< lo que hace un clic (también las pruebas)
    std::function<void()> onClick;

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
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    Kind kind_ = Kind::Tab;
    juce::String text_;
    juce::String glyph_;
    std::uint32_t colour_ = 0;
    decltype(PanelTab::family) family_{};
    bool current_ = false;
    bool bypass_ = false;
    bool missing_ = false;
    bool inactive_ = false;
    bool floating_ = false;
    bool empty_ = false;
    bool pressed_ = false;
    juce::String name_; ///< WS-139: nombre del canal (sólo el activo lo muestra, «2 · Voz 2»)
    bool showName_ = false;

    [[nodiscard]] juce::String channelLabel(int maxWidth) const;
};

class ChainTabsBar : public DesignComponent
{
public:
    ChainTabsBar();
    ~ChainTabsBar() override;

    struct Model
    {
        std::vector<PanelChannelChoice> channels;
        std::vector<PanelTab> tabs;
        std::string activeTitle; ///< título de la pestaña activa (`activeTabTitle`)
        bool canAdd = true;      ///< «+» activo (con SHOW se atenúa)
    };
    /// Reutiliza los botones mientras el número de pestañas y de canales no cambie.
    void setModel(Model model);
    [[nodiscard]] const Model& model() const noexcept
    {
        return model_;
    }

    // Consulta (pruebas y capturas)
    [[nodiscard]] int tabCount() const noexcept
    {
        return static_cast<int>(tabs_.size());
    }
    [[nodiscard]] StripButton* tab(int index);
    [[nodiscard]] int channelButtonCount() const noexcept
    {
        return static_cast<int>(channels_.size());
    }
    [[nodiscard]] StripButton* channelButton(int index);
    [[nodiscard]] IconButton& addButton() noexcept
    {
        return add_;
    }
    /// Rectángulo de la pestaña `index` en coordenadas de la franja (ya con el desplazamiento).
    [[nodiscard]] juce::Rectangle<int> tabBounds(int index) const;
    [[nodiscard]] juce::Rectangle<int> tabsAreaBounds() const noexcept
    {
        return tabsArea_;
    }
    [[nodiscard]] bool scrolls() const noexcept
    {
        return plan_.scrolls;
    }
    [[nodiscard]] int currentTabIndex() const;
    /// WS-139: el canal activo muestra «N · nombre» (recortado por palabra); false = sólo el número.
    void setChannelNames(bool show);
    [[nodiscard]] bool channelNames() const noexcept
    {
        return channelNames_;
    }
    /// WS-139: pestañas que no caben enteras (nunca se pinta una a medias); las anuncia el chip «+N», que abre un menú.
    [[nodiscard]] int hiddenTabCount() const noexcept
    {
        return plan_.hidden;
    }
    [[nodiscard]] juce::Component* hiddenChip() noexcept;
    /// Lo que hace un clic en el chip «+N» (también las pruebas): abre el menú con las pestañas ocultas.
    void showHiddenMenu();
    /// WS-141: el menú del chip «+N» (un elemento por pestaña oculta; el id es el índice en `model().tabs` + 1) y la
    /// elección de un elemento. `showHiddenMenu` los usa; las pruebas los recorren sin abrir una ventana emergente.
    [[nodiscard]] juce::PopupMenu buildHiddenMenu() const;
    void chooseHiddenItem(int menuId);
    /// Lo que hace un toque en el chip «+N»: el mismo `onClick` del chip (abre el menú). Sólo si el chip está visible.
    bool pressHiddenChip();
    /// Quién muestra el menú del chip. Por defecto un `PopupMenu` asíncrono; las pruebas inyectan un selector que
    /// recibe el menú y la acción de elegir, para recorrer chip → menú → `onTab` sin abrir una ventana emergente.
    std::function<void(juce::PopupMenu, std::function<void(int)>)> menuRunner;
    /// WS-209 (c): con `false` la franja no lleva pestañas de plugin, «+» ni chip «+N»: tras el selector de canal sólo
    /// el título del plugin activo (`Model::activeTitle`, no pulsable). Las pestañas siguen existiendo como botones
    /// ocultos (las pruebas y los atajos pueden activarlas). Por defecto `true`.
    void setPluginTabsVisible(bool visible);
    [[nodiscard]] bool pluginTabsVisible() const noexcept
    {
        return tabsVisible_;
    }
    /// WS-209 (c): el tramo del título del plugin activo (sólo sin pestañas), en coordenadas de la franja.
    [[nodiscard]] juce::Rectangle<int> titleBounds() const noexcept
    {
        return titleArea_;
    }
    /// Ancho que piden todas las pestañas a su tamaño ideal, con separaciones (para `planPanelBar`); sin pestañas, el
    /// del título del plugin activo.
    [[nodiscard]] int tabsIdealWidth() const;
    /// Alto que pide la franja (= `ctl`).
    [[nodiscard]] int idealHeight() const noexcept
    {
        return metrics().ctl;
    }

    std::function<void(ChannelId)> onChannel; ///< botón del selector de canal
    std::function<void(PluginId)> onTab;      ///< pestaña (también la activa: no hace nada, la lógica decide)
    std::function<void()> onAdd;              ///< «+»

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    class TabsClip;
    class MoreChip;
    void rebuild();
    void layoutParts();

    Model model_;
    bool channelNames_ = false;
    std::vector<std::unique_ptr<StripButton>> channels_;
    std::vector<std::unique_ptr<StripButton>> tabs_;
    std::unique_ptr<TabsClip> clip_;
    std::unique_ptr<MoreChip> more_; ///< chip «+N» (WS-139)
    IconButton add_;
    TabStripPlan plan_;
    juce::Rectangle<int> channelsArea_, tabsArea_, separator_;
    bool tabsVisible_ = true;        ///< WS-209 (c)
    juce::Rectangle<int> titleArea_; ///< WS-209 (c)
};
} // namespace backlinedsp::ui
