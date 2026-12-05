#pragma once

// WS-209 (b): columnas laterales de la pantalla de plugin. Aquí vive la columna derecha del canal (niveles de entrada
// y salida, fader y mute del canal del plugin mostrado); la parte (c) añade la columna izquierda con la cadena en
// tarjetas. Las posee `PluginScreen` como hijos y las coloca a los lados del hueco del editor. No hablan con el motor:
// avisan por callbacks y quien las monta (la pantalla) manda las órdenes a `IRackSource`.

#include "backlinedsp/ui/BigFader.h"
#include "backlinedsp/ui/BigMeter.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HoldButton.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/rack/MeterHold.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/StageGainLogic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
/// Columna derecha: del canal del plugin que se edita, de arriba abajo, el medidor de entrada (entradas físicas del
/// patch), el fader del canal con su valor en dB, el medidor de salida (después del fader: `ChannelPost`) y «M». Es el
/// mismo valor que el fader y el mute de la tira del Rack: las dos vistas leen `ChannelView::gainDb` / `mute` y mandan
/// `channel.set`. Un bus no tiene entrada física: su medidor de entrada va atenuado y marcado con «—». @thread main
class PanelChannelColumn : public DesignComponent
{
public:
    PanelChannelColumn();

    /// Muestra ese canal (valores del fader y del mute, si es un bus y si está activo). Si cambia de canal se reinician
    /// las retenciones de pico y clip.
    void setChannel(const ChannelView& view);
    /// Sin canal (el plugin ya no existe): la columna se queda quieta y apagada.
    void clearChannel();
    [[nodiscard]] bool hasChannel() const noexcept
    {
        return channel_.isValid();
    }
    [[nodiscard]] ChannelId channel() const noexcept
    {
        return channel_;
    }
    [[nodiscard]] bool isBus() const noexcept
    {
        return bus_;
    }
    /// Alimenta los medidores (30 Hz desde `RackView`, sólo con la pantalla visible). En un bus la entrada no se mueve.
    void setMeters(const ChannelMeters& meters);

    /// WS-214: con `false` el medidor de entrada no está en esta columna (vive en la franja de entrada, a la izquierda
    /// de la cadena) y el fader ocupa su sitio. `PluginScreen` lo pone según las claves del motor (`stageGainsKnown`).
    void setInputMeterShown(bool shown);
    [[nodiscard]] bool inputMeterShown() const noexcept
    {
        return inputMeter_;
    }
    [[nodiscard]] const PanelChannelPlan& plan() const noexcept
    {
        return plan_;
    }

    /// WS-219 (a): píxeles de más que lleva la columna sobre el ancho de serie (el tamaño elegido o, mientras se
    /// arrastra el borde, el que sigue al puntero): crecen el medidor y el fader (y con él el mando y la cifra); el
    /// alto no cambia.
    void setGrowthPx(int extra);
    [[nodiscard]] int growthPx() const noexcept
    {
        return growth_;
    }

    /// WS-209 (c): plegada a una franja (`ctl + 8`): «‹‹» para reabrirla, el medidor de salida estrecho si cabe y «M».
    void setCollapsed(bool collapsed);
    [[nodiscard]] bool collapsed() const noexcept
    {
        return collapsed_;
    }
    /// Plegada sola (no a mano): punto `accent` en el botón y la ayuda dice el motivo.
    void setAutoFolded(bool autoFolded);
    [[nodiscard]] bool autoFolded() const noexcept
    {
        return autoFolded_;
    }
    [[nodiscard]] IconButton& foldButton() noexcept
    {
        return fold_;
    }
    BigMeter& inMeter() noexcept
    {
        return inMeter_;
    }
    BigMeter& outMeter() noexcept
    {
        return outMeter_;
    }
    BigFader& fader() noexcept
    {
        return fader_;
    }
    StripToggle& muteToggle() noexcept
    {
        return mute_;
    }

    /// Cuántas veces se alimentaron los medidores (pruebas: la pantalla oculta no los alimenta).
    [[nodiscard]] int feedCount() const noexcept
    {
        return feeds_;
    }

    std::function<void(ChannelId, float)> onTrim;
    std::function<void(ChannelId, bool)> onMute;
    std::function<void()> onToggleFold; ///< «››» (plegar) / «‹‹» (reabrir)

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    /// WS-214: alto del rótulo «ENTRADA» / «SALIDA» (la franja y la columna derecha lo comparten para alinear sus
    /// faders).
    [[nodiscard]] int captionLabelHeight() const
    {
        return static_cast<int>(std::ceil(consoleFont(ConsoleRole::Caption).getHeight())) + 6;
    }
    ChannelId channel_;
    bool bus_ = false;
    bool inputMeter_ = true; ///< WS-214
    int growth_ = 0;         ///< WS-219 (a)
    int feeds_ = 0;
    bool collapsed_ = false;
    bool autoFolded_ = false;
    IconButton fold_;
    PanelChannelPlan plan_;
    bool busInLive_ = false; ///< un bus con `channelIn`: su medidor de entrada sí mide (WS-211 c)
    BigMeter inMeter_, outMeter_;
    BigFader fader_;
    StripToggle mute_{StripToggle::Kind::Mute, "M", "Mute"};
    MeterHold inHold_, outHold_;
};

/// WS-214: la franja de entrada, en el borde izquierdo de la pantalla de plugin (como el INPUT de Waves SuperRack): de
/// arriba abajo, la cifra en dB (toque = teclear el valor), el rótulo «ENTRADA», el fader vertical de la ganancia de
/// entrada de la cadena del canal (−24…+12 dB, 0 dB marcado; es el `BigFader` del canal con otro recorrido) con el
/// medidor de entrada
/// (`channelIn`, tras la ganancia) a su lado, . No habla con el motor: avisa por `onGain` y quien la monta
/// manda `channel.set {inputGainDb}`. Todo es táctil y nada depende de hover ni de clic derecho; con SHOW sigue viva
/// (es mezcla, como el fader del canal). @thread main
class StripCaptionButton : public IconButton
{
public:
    /// La cifra de la ganancia («+6,0 dB») en la fuente pequeña de la consola, ajustada al ancho de la franja.
    void setCaption(const juce::String& caption);
    [[nodiscard]] const juce::String& caption() const noexcept
    {
        return caption_;
    }
    /// WS-219 (a): la cifra crece con la columna (1 = de serie); siempre ajustada al ancho del botón.
    void setFontScale(float scale);
    [[nodiscard]] float fontScale() const noexcept
    {
        return fontScale_;
    }
    void paint(juce::Graphics&) override;

private:
    juce::String caption_;
    float fontScale_ = 1.0f;
};

class PanelInputStrip : public DesignComponent
{
public:
    PanelInputStrip();

    /// Muestra ese canal. Si cambia de canal se reinician la retención de pico y el medidor.
    void setChannel(const ChannelView& view);
    void clearChannel();
    [[nodiscard]] bool hasChannel() const noexcept
    {
        return channel_.isValid();
    }
    [[nodiscard]] ChannelId channel() const noexcept
    {
        return channel_;
    }
    /// 30 Hz desde `PluginScreen::updateMeters`, sólo con la franja a la vista. Sin dato (`inAfterGain` = false) el
    /// medidor no se mueve: nunca un nivel inventado.
    void setMeters(const ChannelMeters& meters);
    [[nodiscard]] int feedCount() const noexcept
    {
        return feeds_;
    }
    [[nodiscard]] float valueDb() const noexcept
    {
        return fader_.valueDb();
    }
    [[nodiscard]] BigFader& fader() noexcept
    {
        return fader_;
    }
    [[nodiscard]] BigMeter& meter() noexcept
    {
        return meter_;
    }
    [[nodiscard]] StripCaptionButton& captionButton() noexcept
    {
        return caption_;
    }
    [[nodiscard]] TextField& field() noexcept
    {
        return field_;
    }
    [[nodiscard]] const PanelStripPlan& plan() const noexcept
    {
        return plan_;
    }
    /// WS-219 (b3): «Escuchar entrada» bajo el fader (hueco del alto de la «M»). Momentáneo: `onListen(canal, true)` al
    /// pulsar y `(canal, false)` al soltar, ocultar, cambiar de canal o perder el foco con la tecla; una sola vez. Sólo
    /// se enciende con el estado publicado (`listenInput`); con el motor sin la clave el hueco queda vacío.
    [[nodiscard]] HoldButton& listenButton() noexcept
    {
        return listen_;
    }
    [[nodiscard]] bool listenShown() const noexcept
    {
        return isVisible() && listen_.isVisible();
    }
    /// Suelta la retención si está pulsada (una sola vez).
    void releaseListen()
    {
        listen_.release();
    }
    std::function<void(ChannelId, bool)> onListen;

    /// WS-219 (a): píxeles de más sobre el ancho de serie; crecen el medidor, el fader y la cifra.
    void setGrowthPx(int extra);
    [[nodiscard]] int growthPx() const noexcept
    {
        return growth_;
    }
    /// Teclear el valor: abre el campo sobre el rótulo; Intro lo manda, Esc o perder el foco lo cancela o lo manda
    /// según valga el texto. `commitText` devuelve true si valía.
    void beginEdit();
    [[nodiscard]] bool editing() const noexcept
    {
        return field_.isVisible();
    }
    bool commitText();
    void cancelEdit();
    [[nodiscard]] bool entryError() const noexcept
    {
        return entryError_;
    }
    /// (dB, ¿gesto terminado?): una orden por cada décima distinta mientras se arrastra (`false`); el tecleo y «0 dB»
    /// mandan una (`true`).
    std::function<void(float, bool)> onGain;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    /// WS-214: alto del rótulo «ENTRADA» / «SALIDA» (la franja y la columna derecha lo comparten para alinear sus
    /// faders).
    [[nodiscard]] int captionLabelHeight() const
    {
        return static_cast<int>(std::ceil(consoleFont(ConsoleRole::Caption).getHeight())) + 6;
    }
    void emit(float db, bool final);
    void applyListen(const ChannelView& view);
    void syncValueText();
    void styleField();

    ChannelId channel_;
    PanelStripPlan plan_;
    StripCaptionButton caption_;
    BigMeter meter_;
    BigFader fader_;
    HoldButton listen_;
    bool listenKnown_ = false;
    TextField field_;
    MeterHold hold_;
    float lastSent_ = 0.0f;
    bool haveSent_ = false;
    bool entryError_ = false;
    int growth_ = 0; ///< WS-219 (a)
    int feeds_ = 0;
};

/// WS-219 (a): borde de arrastre de una columna de fader. Se coloca sobre el límite interior de la columna (la franja
/// de entrada, por su derecha; la columna del canal, por su izquierda). Es un objetivo grande (alto de toda la columna
/// y una zona de agarre ancha) con una línea fina gris y tres puntos dibujados sobre el límite (WS-219 c: acento con
/// ratón, foco o arrastre). Ratón y dedo, sin hover ni clic derecho. Arrastrar: la columna sigue al puntero entre el
/// tamaño de serie y el grande (`onDrag` con los píxeles de más); al soltar manda `onRelease` con el último valor
/// (quien lo monta encaja al tamaño más cercano). Doble toque
/// (`mouseDoubleClick` llega DESPUÉS del segundo `mouseUp`): `onReset` (tamaño de serie). Las teclas ← y → (con foco)
/// cambian de tamaño con `onStep(±1)`. No habla con el motor. @thread main
class FaderResizeEdge : public DesignComponent
{
public:
    enum class Side : std::uint8_t
    {
        GrowsRight, ///< el borde derecho de la columna: arrastrar a la derecha la ensancha (franja de entrada)
        GrowsLeft   ///< el borde izquierdo de la columna: arrastrar a la izquierda la ensancha (columna del canal)
    };
    explicit FaderResizeEdge(Side side);

    /// Límites de `extra` (el de serie y el grande) y x local (en el componente) del límite de la columna, donde va la
    /// barra.
    void setRange(int minExtra, int maxExtra);
    void setBorderX(int x);
    [[nodiscard]] int borderX() const noexcept
    {
        return borderX_;
    }
    [[nodiscard]] bool dragging() const noexcept
    {
        return dragging_;
    }
    [[nodiscard]] Side side() const noexcept
    {
        return side_;
    }

    std::function<int()> currentExtra;  ///< el `extra` vigente al pulsar
    std::function<void(int)> onDrag;    ///< `extra` que sigue al puntero (mientras se arrastra)
    std::function<void(int)> onRelease; ///< `extra` al soltar tras arrastrar
    std::function<void()> onReset;      ///< doble toque: de serie
    std::function<void(int)> onStep;
    /// El arrastre se canceló sin soltar (perdió el ratón, el foco, la visibilidad o el árbol, o Esc): quien lo monta
    /// vuelve al tamaño guardado.
    std::function<void()> onCancel;
    /// Cancela un arrastre en curso (no hace nada si no hay uno); avisa por `onCancel`.
    void cancelDrag(); ///< flechas: -1 más estrecho, +1 más ancho

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void focusGained(FocusChangeType cause) override;
    void focusLost(FocusChangeType) override;
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }
    /// WS-219 (c, 1B): `true` si el borde se pinta en el color de acento (ratón encima, foco de teclado o arrastre).
    [[nodiscard]] bool lit() const;

protected:
    void styleChanged() override
    {
        repaint();
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    [[nodiscard]] int extraFor(const juce::MouseEvent& e) const;
    Side side_;
    int minExtra_ = 0, maxExtra_ = 0, borderX_ = 0;
    int startExtra_ = 0, lastExtra_ = 0, downScreenX_ = 0;
    bool dragging_ = false;
    bool keyboardFocus_ = false; ///< WS-219 (c): el foco llegó por teclado (Tab); el de un clic no enciende el borde
    bool hover_ = false;         ///< WS-219 (c): el ratón está encima (sólo cambia el dibujo; nada depende de ello)
};

/// `juce::Viewport` que avisa al desplazarse (la columna pide entonces las miniaturas de lo que se descubre).
class ScrollWatchViewport : public juce::Viewport
{
public:
    std::function<void()> onScrolled;
    void visibleAreaChanged(const juce::Rectangle<int>&) override
    {
        if (onScrolled)
            onScrolled();
    }
};

/// Columna izquierda: la cadena del canal en tarjetas (desplegada, `5·ctl`) o en una franja de iniciales (plegada,
/// `ctl + 8`). Una tarjeta por plugin, en orden de proceso: celda ON/BYP (la del módulo del Rack), nombre, miniatura
/// del editor (o el dibujo de trazo de su familia) y mini-medidor de salida; la del plugin que se edita lleva borde y
/// barra `accent`. Tocar una tarjeta o un botón de la franja cambia de plugin (`onSelect`); la celda ON/BYP manda el
/// bypass. No reordena ni quita plugins (eso sigue en el Rack y la Cadena). Las miniaturas se piden sólo para las
/// tarjetas visibles, nunca con `refresh`, y respetan «Miniaturas de los plugins». @thread main
class PanelChainColumn : public DesignComponent
{
public:
    explicit PanelChainColumn(IRackSource& source);
    ~PanelChainColumn() override;

    /// Las tarjetas (orden de proceso). `canAdd` = false (SHOW) deja «+ Plugin» atenuado: al tocarlo sólo dice el
    /// motivo.
    void setCards(std::vector<SideCard> cards, bool canAdd);
    [[nodiscard]] const std::vector<SideCard>& cards() const noexcept
    {
        return cards_;
    }
    void setCollapsed(bool collapsed);
    [[nodiscard]] bool collapsed() const noexcept
    {
        return collapsed_;
    }
    /// Plegada sola (no a mano): punto `accent` en «››» y la ayuda dice el motivo.
    void setAutoFolded(bool autoFolded);
    [[nodiscard]] bool autoFolded() const noexcept
    {
        return autoFolded_;
    }
    /// Preferencia «Miniaturas de los plugins»: con No no se pide ninguna miniatura (dibujo de familia).
    void setShowThumbnails(bool show);
    /// Pide las miniaturas de las tarjetas visibles que cambiaron (una vez por revisión y ancho). Nunca `refresh`.
    void updateThumbnails();
    /// Mini-medidores (los alimenta `PluginScreen::updateMeters`, sólo con la pantalla visible).
    void updateMeters();
    /// Vacía la caché de miniaturas y las peticiones (al cerrar la pantalla).
    void clearThumbnails();

    /// Ancho que ocupa con el plegado actual.
    [[nodiscard]] int preferredWidth() const;

    // Consulta (pruebas y capturas)
    [[nodiscard]] int cardCount() const noexcept
    {
        return static_cast<int>(cards_.size());
    }
    /// Rectángulo de la tarjeta (o del botón de la franja) `index` en coordenadas de la columna; vacío si no se ve.
    [[nodiscard]] juce::Rectangle<int> cardBounds(int index) const;
    [[nodiscard]] juce::Component* cardComponent(int index);
    /// Lo que hace un toque en la tarjeta o el botón (también las pruebas).
    void tapCard(int index);
    /// Lo que hace un toque en la celda ON/BYP de la tarjeta `index`.
    void tapBypass(int index);
    [[nodiscard]] IconButton& foldButton() noexcept
    {
        return fold_;
    }
    [[nodiscard]] IconButton& addButton() noexcept
    {
        return add_;
    }
    [[nodiscard]] juce::Viewport& viewport() noexcept
    {
        return viewport_;
    }
    /// Miniatura decodificada de la tarjeta `index` (nula si no hay) y cuántas imágenes tiene la caché.
    [[nodiscard]] juce::Image thumbnailOf(int index) const;
    [[nodiscard]] int thumbnailRequestsSent() const noexcept
    {
        return requestsSent_;
    }
    [[nodiscard]] const ThumbnailCache& thumbnailCache() const noexcept
    {
        return thumbs_;
    }
    /// Pico del mini-medidor de la tarjeta `index` (dB; el mínimo si no hay medidor).
    [[nodiscard]] float peakOf(int index) const;
    /// Texto de estado que pinta la tarjeta `index` cuando no está activa ni en bypass («Falta el plugin», ...).
    [[nodiscard]] juce::String stateCaptionOf(int index) const;

    std::function<void(PluginId)> onSelect;
    std::function<void(PluginId, bool)> onBypass; ///< (plugin, nuevo estado de bypass)
    std::function<void()> onAdd;                  ///< «+ Plugin»
    std::function<void()> onToggleFold;           ///< «‹‹» / «››»

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    class Card;
    class RailButton;
    class Content;
    void rebuild();
    void layoutAll();
    void revealIfPending();
    [[nodiscard]] int cardHeight() const;

    IRackSource& source_;
    std::vector<SideCard> cards_;
    bool collapsed_ = false;
    bool autoFolded_ = false;
    bool canAdd_ = true;
    bool showThumbs_ = true;
    ScrollWatchViewport viewport_;
    std::unique_ptr<Content> content_;
    std::vector<std::unique_ptr<juce::Component>> items_;
    IconButton fold_, add_;
    ThumbnailCache thumbs_{4U * 1024U * 1024U};
    ThumbnailRequests requests_;
    int requestsSent_ = 0;
    bool pendingReveal_ = false; ///< hay que llevar la lista a la tarjeta activa (cambió el plugin activo o se rehízo)
    PluginId revealedPlugin_;    ///< el plugin activo al que se llevó la lista por última vez
    juce::Rectangle<int> headerArea_;
};
} // namespace backlinedsp::ui
