#pragma once

#include "backlinedsp/ui/ConfirmButton.h"
#include "backlinedsp/ui/CutsCounter.h"
#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/SoloIndicator.h"
#include "backlinedsp/ui/Theme.h"
#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/ModeNav.h"
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/ReasonLine.h"
#include "backlinedsp/ui/rack/TopBarLayout.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

// WS-091: barras superior e inferior del Rack (WS-114 b: la inferior es ahora la franja de modos, `RackModeBar`) en el
// sistema de diseño v2. Alto `ctl + 2·barPad`, tokens, Plex e
// iconos propios. La API pública es la de la v1 (la usan RackView y las pruebas de WS-039, WS-050, WS-059, WS-081 y
// WS-090); donde el tipo del botón cambió (WsButton -> IconButton) quedan los mismos nombres de acceso y de callbacks.
namespace backlinedsp::ui
{
/// WS-253 (ronda 6, N10): mínimo de la ventana principal a una densidad y tamaño de letra. Con letra normal y grande es
/// el de siempre (1024x640 en Compacto y Normal, 1180x720 en Táctil); con la letra XL el ancho sube lo justo para que
/// la barra superior quepa en el peor caso (`RackTopBar::requiredWindowWidth`). No mira la pantalla: el recorte al área
/// útil lo hace `effectiveMinimum` / `AppRoot::applyWindowLimits`. Hilo principal. WS-258 (D6): nunca baja de los
/// mínimos de la beta.27 (suelo explícito por densidad y letra en `RackBars.cpp`).
[[nodiscard]] WindowSize minimumWindowSizeFor(Density density, TextScale scale);

/// Bloque de snapshot de la barra superior: muestra de color, «12 · Canción 3», «sig.: Canción 4» y chip de cambios.
/// Tocarlo abre la vista Snapshots.
class SnapshotBlock : public DesignComponent
{
public:
    SnapshotBlock()
    {
        setWantsKeyboardFocus(true);
    }
    struct Content
    {
        juce::String name;   ///< «12 · Canción 3» (o «Sin snapshot»)
        juce::String number; ///< «12»
        juce::String next;   ///< «sig.: Canción 4»; vacío = no hay siguiente
        juce::String chip;   ///< «3 cambios»; vacío = sin chip
        std::uint32_t colourArgb = 0;
        bool hasCue = true; ///< false = «Sin cue»: no hay muestra de color que pintar (WS-253 ronda 7, O-N6)
    };
    void setContent(const Content& content);
    /// Qué se enseña según el recorte de la barra (ver `TopBarLevel`).
    void setVisibleParts(bool showNext, bool showChip, bool numberOnly);
    const Content& content() const noexcept
    {
        return content_;
    }
    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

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
    void updateTitle();

    Content content_;
    bool showNext_ = true, showChip_ = true, numberOnly_ = false;
    bool pressed_ = false;
};

// Barra superior: marca, nombre del show e insignia SHOW; snapshot actual entre dos chevrons; estado, SHOW y PÁNICO.
class RackTopBar : public DesignComponent
{
public:
    RackTopBar();

    using DesignComponent::setStyle;
    /// Compatibilidad con la v1: tema y densidad; el tamaño de texto es el vigente de la app (`currentTextScale`).
    void setStyle(const Theme& theme, Density density)
    {
        DesignComponent::setStyle(theme.mode(), density, currentTextScale());
    }

    void setState(const RackState& state);
    /// Sólo repinta si el texto del CPU (entero) cambia.
    void setCpuPercent(float cpu);

    std::function<void(int)> onSnapshotStep; // -1 / +1
    /// WS-081: vista previa del recall. `delta` -1/+1 (el botón), `on` true mientras se mantiene pulsado (pulsación
    /// larga de 500 ms, que no da el paso) o el ratón está encima. Solo marca; no envía nada al motor.
    std::function<void(int, bool)> onSnapshotPreview;
    /// WS-091: se tocó el bloque de snapshot (abre la vista Snapshots).
    std::function<void()> onSnapshotBlock;
    /// Cambios que traería el snapshot siguiente (chip del bloque); 0 = sin chip.
    int nextChanges() const noexcept
    {
        return nextChanges_;
    }
    /// Sirve a las pruebas: simula el comienzo/fin de la pulsación larga o del ratón encima del botón.
    IconButton& nextButton() noexcept
    {
        return next_;
    }
    IconButton& prevButton() noexcept
    {
        return prev_;
    }
    SnapshotBlock& snapshotBlock() noexcept
    {
        return block_;
    }
    std::function<void(bool)>
        onShowMode; // true: activar (un toque); false: ya confirmado (pulsación larga o doble toque)
    std::function<void()> onShowDisableArmed; // primer toque corto: la vista muestra cómo confirmar

    ConfirmButton& showSwitch() noexcept
    {
        return show_;
    }

    // ---- WS-050 (b): botón de pánico, siempre visible (también en SHOW). Un toque lo activa; apagarlo exige mantener
    // pulsado 1 s (ConfirmGesture::holdMs). Sin doble toque: una pulsación corta con el pánico activo sólo avisa.
    std::function<void(bool)> onPanic;     ///< true: encender (un toque); false: pulsación larga completada
    std::function<void()> onPanicHoldHint; ///< toque corto con el pánico activo
    /// Estado del motor y reloj local para "activo · N s". Sólo repinta si cambia el texto o el estado.
    void setPanic(const PanicInfo& panic, std::int64_t nowLocalMs);
    ConfirmButton& panicButton() noexcept
    {
        return panic_;
    }
    juce::Rectangle<int> panicArea() const noexcept
    {
        return panic_.getBounds();
    }

    /// Alto de la barra: `ctl + 2·barPad` (C 40, N 60, T 72 con el texto normal).
    static int preferredHeight(Density d)
    {
        const auto m = layoutFor(d, currentTextScale());
        return m.ctl + 2 * m.barPad;
    }

    /// WS-253 (ronda 6, N10): el ancho de ventana (px) con el que la barra superior cabe en el PEOR caso (SHOW puesto,
    /// con indicador de solo, cortes y avisos en rojo) con todos los niveles de acortado de `planTopBar`, más un hueco
    /// (`gap`) de margen. Se mide con una barra de prueba a la densidad y letra dadas: ninguna constante, sale de
    /// `minTopBarWidth` (que usa `planTopBar`). Hilo principal (usa fuentes).
    [[nodiscard]] static int requiredWindowWidth(Density density, TextScale scale);

    /// WS-039 (c): reparto de la zona de título (marca, nombre del show, insignia SHOW) en coordenadas de la barra.
    /// Ningún tramo visible se solapa con otro ni sale de `titleArea()`.
    struct TitleGeometry
    {
        juce::Rectangle<int> brand, name, badge;
        BadgeText badgeText = BadgeText::Full;
    };
    const TitleGeometry& titleGeometry() const noexcept
    {
        return title_;
    }
    /// WS-230 (d): la marca son dos tramos de la misma fuente (`ConsoleRole::Brand`), sin espacio entre ambos:
    /// «BACKLINE» con `fg` y «DSP» con `fg3`. La medida del reparto y el dibujo salen de estas dos cadenas (un solo
    /// origen).
    static constexpr std::string_view kBrandLight = "BACKLINE";
    static constexpr std::string_view kBrandDim = "DSP";
    struct BrandMeasure
    {
        int light = 0, dim = 0;
        [[nodiscard]] int total() const noexcept
        {
            return light + dim + 2; // los 2 px de holgura que ya llevaba la marca (WS-180 a)
        }
    };
    [[nodiscard]] BrandMeasure measureBrand() const;
    juce::Rectangle<int> titleArea() const noexcept
    {
        return titleArea_;
    }

    /// WS-091: recorte actual de la barra y rectángulo del estado.
    [[nodiscard]] TopBarLevel level() const noexcept
    {
        return plan_.level;
    }
    [[nodiscard]] const TopBarPlan& plan() const noexcept
    {
        return plan_;
    }
    /// Las medidas con las que se repartió la barra la última vez (para auditar y para las capturas de WS-253).
    [[nodiscard]] const TopBarMeasure& measure() const noexcept
    {
        return measure_;
    }
    juce::Rectangle<int> statusArea() const noexcept
    {
        return statusArea_;
    }
    /// Todos los rectángulos visibles de la barra (en coordenadas de la barra) para auditar que ninguno se solapa ni se
    /// sale: marca, nombre, insignia, ◀, bloque, ▶, estado, SHOW y PÁNICO. Sólo los no vacíos.
    [[nodiscard]] std::vector<juce::Rectangle<int>> visibleParts() const;
    /// Texto del estado tal como se pinta («48 kHz · 64 · CPU 23 %», más «3 cortes» con el audio abierto).
    [[nodiscard]] juce::String statusText() const;
    /// Cortes de audio que cuentan (el número del contador).
    [[nodiscard]] int xruns() const noexcept
    {
        return xruns_;
    }

    // ---- WS-153 (fase c) y WS-253 (a), ronda 4 (N7 = Q): el indicador único «N cortes · M avisos». Es un botón:
    // tocarlo abre el panel de avisos y cortes (dos partes).
    /// Se tocó el indicador (abre o cierra el panel).
    std::function<void()> onCuts;
    /// Lo que enseña la parte de avisos del indicador (lo decide quien guarda los avisos: la ventana).
    void setAlerts(const AlertsState& state);
    [[nodiscard]] const AlertsState& alerts() const noexcept
    {
        return alerts_;
    }
    /// Todo el indicador (cortes y avisos); es el mismo componente que `cutsCounter()`.
    CutsCounter& indicator() noexcept
    {
        return cuts_;
    }
    CutsCounter& cutsCounter() noexcept
    {
        return cuts_;
    }
    /// ¿Hay parte de cortes en el indicador? Con el audio cerrado y sin cortes no hay medida: no se enseña esa parte
    /// (el indicador sigue ahí, con la entrada a los avisos).
    [[nodiscard]] bool cutsVisible() const noexcept
    {
        return cutsVisible_;
    }
    /// Zona del contador en coordenadas de la barra (vacía si no se ve).
    [[nodiscard]] juce::Rectangle<int> cutsArea() const noexcept
    {
        return xrunArea_;
    }
    // ---- WS-252 (c): indicador de solo («ESCUCHA · Voz» ámbar / «SOLO EN LA PA · Voz» rojo). Tocarlo quita todos los
    // solos.
    /// Se tocó el indicador: recibe los canales en solo para quitarlos.
    std::function<void(const std::vector<ChannelId>&)> onSoloClear;
    SoloIndicator& soloIndicator() noexcept
    {
        return solo_;
    }
    [[nodiscard]] juce::Rectangle<int> soloArea() const noexcept
    {
        return soloArea_;
    }
    /// Reloj de pared (ms desde 1970) con el que el contador decide «reciente» (60 s); por defecto el del sistema.
    void setClock(std::function<std::int64_t()> clock);
    /// Avanza el contador con el reloj: a los 60 s quita el relleno. Barato (sólo repinta si cambia el aspecto).
    void tickCuts();

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void relayout();
    void wirePreview(IconButton& button, int delta);
    void setPreview(int delta, bool hold, bool hover);
    [[nodiscard]] juce::String cpuPartText() const;
    [[nodiscard]] juce::String xrunsText() const;
    [[nodiscard]] std::int64_t clockNow() const;

    int nextChanges_ = 0;
    bool previewHold_[2] = {false, false}, previewHover_[2] = {false, false}; ///< [0] anterior, [1] siguiente
    juce::String showName_, rateText_, cpuText_ = "CPU 0 %";
    int xruns_ = 0;
    bool cutsVisible_ = false;
    AlertsState alerts_; // WS-253 (a), ronda 4: la parte de avisos del indicador
    std::function<std::int64_t()> clock_;
    TitleGeometry title_;
    bool canPrev_ = false, canNext_ = false;
    IconButton prev_, next_;
    SnapshotBlock block_;
    HelpZone statusZone_{"topbar.status"}; // WS-154: ayuda del texto pintado
    CutsCounter cuts_;                     // WS-153 (c): contador de cortes (botón con ayuda `topbar.xruns`)
    SoloIndicator solo_;                   // WS-252 (c): indicador de solo (botón con ayuda `topbar.solo-*`)
    juce::Rectangle<int> soloArea_;
    ConfirmButton show_{"SHOW", true, "Modo SHOW"};
    ConfirmButton panic_{juce::String::fromUTF8("PÁNICO"), false,
                         juce::String::fromUTF8("Botón de pánico, desactivado")};
    PanicInfo panicInfo_;
    bool showMode_ = false;
    TopBarPlan plan_;
    TopBarMeasure measure_;
    juce::Rectangle<int> titleArea_, statusArea_, cpuArea_, xrunArea_;
};

// Franja de modos (WS-114 b, ADR-0012 decisión 2): fila bajo la barra superior que sustituye a la barra inferior de
// WS-091. Rack · Cadena · Cues · Canales · Mapping (icono y rótulo; todos sólo icono si no caben o con la
// preferencia «Barra de modos compacta») y, a la derecha, contador de Free, latencia, paleta de comandos y el icono de
// Ajustes. WS-253 (a): el motivo de «esto no se puede» (`setReason`) sale en UNA línea de texto, sin caja, en el hueco
// que queda entre el último modo y los iconos de la derecha (donde se calla la latencia mientras dura). Mide `ctl +
// 2·barPad`, igual que la barra a la que sustituye (coste vertical cero).
class RackModeBar : public DesignComponent
{
public:
    RackModeBar();

    using DesignComponent::setStyle;
    void setStyle(const Theme& theme, Density density)
    {
        DesignComponent::setStyle(theme.mode(), density, currentTextScale());
    }

    void setState(const RackState& state);
    /// WS-253 (a): la línea de motivo. Texto vacío = se borra (y vuelven el contador y la latencia).
    void setReason(const juce::String& text, ReasonKind kind);
    /// Lo que se pinta de la línea de motivo (WS-253 ronda 8): el texto entero si cabe; si no, las palabras enteras que
    /// quepan más «…» (si ni la primera palabra cabe, el texto entero y JUCE lo corta como siempre).
    [[nodiscard]] juce::String reasonDisplayText() const;
    [[nodiscard]] const juce::String& reasonText() const noexcept
    {
        return reason_;
    }
    [[nodiscard]] ReasonKind reasonKind() const noexcept
    {
        return reasonKind_;
    }
    /// Dónde se pinta el motivo, en coordenadas de la franja (vacío si no hay motivo o no queda hueco).
    [[nodiscard]] juce::Rectangle<int> reasonArea() const noexcept
    {
        return reason_.isEmpty() ? juce::Rectangle<int>() : reasonArea_;
    }
    /// Dónde cabría la línea de motivo aunque no haya ninguna (para auditar solapes y capturas).
    [[nodiscard]] juce::Rectangle<int> reasonSlot() const noexcept
    {
        return reasonArea_;
    }

    /// Resalta el modo de origen (nullopt = ninguno) y, aparte, el icono de Ajustes cuando su pantalla está abierta.
    void setActiveMode(std::optional<Mode> mode);
    void setSettingsActive(bool active);
    [[nodiscard]] std::optional<Mode> activeMode() const noexcept
    {
        return active_;
    }
    /// Preferencia «Barra de modos compacta (sólo iconos)»: mismo alto, sin rótulos.
    void setCompact(bool compact);
    [[nodiscard]] bool compact() const noexcept
    {
        return compact_;
    }
    /// Atenúa un modo con el motivo (Canales y Mapping hasta los bloques c y d). Pulsarlo llama a `onModeBlocked` y no
    /// a `onMode`. SHOW no atenúa modos (ADR-0012 decisión 5).
    void setModeBlocked(Mode mode, bool blocked, const juce::String& reason = {});
    [[nodiscard]] bool modeBlocked(Mode mode) const noexcept
    {
        return !blockedReason_[static_cast<std::size_t>(modeIndex(mode))].isEmpty();
    }
    [[nodiscard]] const juce::String& modeBlockedReason(Mode mode) const noexcept
    {
        return blockedReason_[static_cast<std::size_t>(modeIndex(mode))];
    }

    std::function<void(Mode)> onMode;
    std::function<void(const juce::String&)> onModeBlocked; ///< motivo del modo atenuado que se tocó
    std::function<void()> onSettings;                       ///< icono de Ajustes
    /// CA-b6: icono de la biblioteca de plugins (el cajón en modo explorar; no es un modo). Con SHOW queda atenuado con
    /// el motivo (el cajón no se abre con SHOW, invariante 5 de ADR-0012): pulsarlo llama a `onModeBlocked`.
    std::function<void()> onLibrary;
    IconButton& libraryButton() noexcept
    {
        return library_;
    }
    void setLibraryBlocked(bool blocked, const juce::String& reason = {});
    [[nodiscard]] bool libraryBlocked() const noexcept
    {
        return !libraryBlockedReason_.isEmpty();
    }
    /// El cajón de la biblioteca está abierto (resalta el icono).
    void setLibraryActive(bool active);
    /// WS-059: botón de paleta de comandos (el camino táctil; con teclado es Ctrl/Cmd+K). Sólo icono.
    std::function<void()> onPalette;
    IconButton& paletteButton() noexcept
    {
        return palette_;
    }
    IconButton& settingsButton() noexcept
    {
        return settings_;
    }
    /// WS-154: botón «?» (modo ayuda). Quien aloja la franja le pone `onClick`.
    HelpButton& helpButton() noexcept
    {
        return help_;
    }
    [[nodiscard]] IconButton& modeButton(Mode mode) noexcept
    {
        return *modes_[static_cast<std::size_t>(modeIndex(mode))];
    }
    /// true = botones con icono y rótulo; false = todos sólo icono (con título).
    [[nodiscard]] bool modesLabelled() const noexcept
    {
        return plan_.labels;
    }
    [[nodiscard]] const ModeBarPlan& plan() const noexcept
    {
        return plan_;
    }
    [[nodiscard]] const juce::String& counterText() const noexcept
    {
        return counterText_;
    }
    [[nodiscard]] const juce::String& latencyText() const noexcept
    {
        return latencyText_;
    }
    juce::Rectangle<int> counterArea() const noexcept
    {
        return counterArea_;
    }
    juce::Rectangle<int> latencyArea() const noexcept
    {
        return latencyArea_;
    }
    /// Rectángulos visibles (modos, contador o línea de motivo, latencia, paleta y Ajustes) para auditar solapes.
    [[nodiscard]] std::vector<juce::Rectangle<int>> visibleParts() const;

    /// Alto de la franja: `ctl + 2·barPad`.
    static int preferredHeight(Density d)
    {
        const auto m = layoutFor(d, currentTextScale());
        return m.ctl + 2 * m.barPad;
    }

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    void relayout();
    [[nodiscard]] int labelledWidth(const juce::String& label) const;

    std::array<std::unique_ptr<IconButton>, kModeBarCount> modes_;
    std::array<juce::String, kModeBarCount> blockedReason_;
    IconButton settings_;
    HelpButton help_;                                                    // WS-154: modo ayuda
    HelpZone counterZone_{"mode.counter"}, latencyZone_{"mode.latency"}; // WS-154: ayuda de los textos pintados
    HelpZone reasonZone_{"mode.reason"};                                 // WS-253 (a): ayuda de la línea de motivo
    IconButton library_;
    juce::String libraryBlockedReason_;
    IconButton palette_;
    std::optional<Mode> active_;
    bool compact_ = false;
    juce::String reason_, counterText_, latencyText_;
    ReasonKind reasonKind_ = ReasonKind::Error;
    ModeBarPlan plan_;
    juce::Rectangle<int> counterArea_, latencyArea_, reasonArea_;
};

} // namespace backlinedsp::ui
