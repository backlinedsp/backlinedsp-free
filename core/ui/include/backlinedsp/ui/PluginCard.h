#pragma once

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"
#include "backlinedsp/ui/rack/ModuleLogic.h"
#include "backlinedsp/ui/rack/StripLayout.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
struct PluginCardModel
{
    std::string name;   ///< UTF-8
    std::string format; ///< «VST3», «CLAP», «AU»
    std::string vendor;
    double latencyMs = -1.0; ///< < 0 = no medida (no se enseña)
    CardState state = CardState::Active;
    std::string reason; ///< motivo corto del fallo o de «inactivo»; vacío = el predeterminado
    PluginFamily family = PluginFamily::Other;
    bool pinned = false;               ///< plugin fijado: `pinFilled` tras el nombre
    bool floating = false;             ///< WS-113: tiene una ventana flotante abierta: `openExternal` tras el nombre
    EyeStatus eye = EyeStatus::Hidden; ///< WS-155: ojo «ver en ventana flotante» (Hidden = la tarjeta no lo enseña)
    int position = 0;          ///< posición en la cadena (base 1) si la tira tiene tarjetas ocultas; 0 = no se enseña
    float activityDb = kMinDb; ///< pico de salida del plugin (punto `plugin` de `meters`)
    bool clipping = false;     ///< a 0 dBFS o más (la retención de 2 s es de quien alimenta)
    juce::Image thumbnail; ///< miniatura de WS-086 (b); WS-180 (b) ya no la enseña y WS-210 ya no la rellena (sin uso)
    /// WS-220 (b): el bypass GUARDADO del plugin cuando se conoce; `state` puede ser `Bypass` sólo porque se escucha
    /// sin el plugin, y entonces el interruptor ON/BYP actúa sobre el guardado. Vacío = el estado manda: lo usan los
    /// modelos que se construyen sólo por estado (la galería de diseño, las vistas previas y los tests de la tarjeta),
    /// donde no hay escucha y el estado pintado ES el guardado. Todo modelo de un slot real sale de `makeCardModel`,
    /// que lo rellena siempre; por eso no se hace obligatorio (obligarlo rompería esos modelos sin ganar nada).
    std::optional<bool> savedBypass;
    bool missing = false; ///< WS-180 (b): el plugin falta en esta máquina («FALTA» en lugar de «FALLO»)
};

/// WS-220 (b): el valor que manda el interruptor ON/BYP de la tarjeta al tocarlo: lo opuesto al bypass GUARDADO (si se
/// conoce), no al estado pintado (que puede ser «Bypass» sólo porque se escucha sin el plugin).
[[nodiscard]] inline bool cardBypassTarget(const PluginCardModel& model) noexcept
{
    return model.savedBypass ? !*model.savedBypass : model.state != CardState::Bypass;
}

/// Texto del estado en la línea de meta cuando no es el normal («En bypass», «Cargando… (en seco)», ...). Vacío en
/// `Active`. UTF-8.
[[nodiscard]] std::string cardStatusText(const PluginCardModel& model);
/// Meta de la tarjeta llena en sus partes, de más a menos prescindible: fabricante, formato, latencia, posición.
/// Cada parte es UTF-8; las que no aplican van vacías.
struct CardMetaParts
{
    std::string position, format, latency, vendor;
    std::string latencyBare; ///< WS-308: la latencia sin la unidad («1,3»), para la forma estrecha de la meta
};
[[nodiscard]] CardMetaParts cardMetaParts(const PluginCardModel& model);
/// Une las partes con « · ». `dropVendor` y `dropFormat` las quitan (en ese orden de prioridad).
[[nodiscard]] std::string joinMeta(const CardMetaParts& parts, bool dropVendor, bool dropFormat);

/// WS-180 (b): celda de bypass del módulo: LED (lleno = activo, hueco = bypass/cargando/inactivo) y su texto. Es un
/// `IconButton` (toque, teclado, accesibilidad) con otro dibujo. @thread main
class ModuleBypassCell : public IconButton
{
public:
    void setLook(const ModuleLook& look);
    [[nodiscard]] const ModuleLook& look() const noexcept
    {
        return look_;
    }
    void paint(juce::Graphics&) override;

private:
    ModuleLook look_;
};

/// WS-204: celda «KEY» de un módulo de plugin que admite key (sidechain), en la Cadena: «KEY» sin key o «KEY ← 3 Bombo»
/// con ella. Un toque abre «Key desde…». El rótulo se acorta (el nombre del canal, nunca su número) si no cabe.
/// `IconButton` (toque, teclado, accesibilidad) con otro dibujo. @thread main
class ModuleKeyCell : public IconButton
{
public:
    /// Orígenes de la key («3 Bombo», un plugin o «unión»); vacío = sin key.
    void setOrigins(std::vector<std::string> origins);
    /// SHOW: la celda sigue ahí y se toca (explica el bloqueo), pero se ve atenuada.
    void setLocked(bool locked);
    /// El rótulo que se pinta con el ancho actual.
    [[nodiscard]] juce::String displayText() const;
    void paint(juce::Graphics&) override;

private:
    std::vector<std::string> origins_;
    bool locked_ = false;
};

/// WS-163 (a): selector «Ent 2 ▾» de la Entrada de un canal, en la Cadena. Un toque abre las entradas del dispositivo.
/// `IconButton` (toque, teclado, accesibilidad) con otro dibujo: el puerto en la fuente de consola y un triángulo
/// dibujado. Con SHOW se ve atenuado (se toca igual: explica el bloqueo). @thread main
class ModulePatchCell : public IconButton
{
public:
    /// «Ent 2», «Ent 5-6», «Sin entrada», «Ent 3 · no disponible».
    void setPort(const juce::String& port);
    /// WS-308 (X5): las formas del rótulo, de la más completa a la más corta, cada una de su clave («Ent 3 · no
    /// disponible», «Ent 3»). La celda pinta la primera que cabe; si ninguna cabe, la última con «…» (recorte de ajuste
    /// por caracteres). Nada se busca ni se corta en el texto de una forma que sí cabe.
    void setPortForms(std::vector<juce::String> forms);
    [[nodiscard]] const juce::String& port() const noexcept
    {
        return port_;
    }
    void setLocked(bool locked);
    [[nodiscard]] bool locked() const noexcept
    {
        return locked_;
    }
    /// WS-226: con `true` (el selector de un nodo de la Cadena) la celda es una caja con borde propio, sin el filete de
    /// arriba; sin él, la celda de siempre (a ras de su contenedor).
    void setFramed(bool framed);
    /// El rótulo que se pinta con el ancho actual (el mismo `port`: la celda mide lo que el nodo y siempre cabe).
    [[nodiscard]] juce::String displayText() const;
    void paint(juce::Graphics&) override;

private:
    juce::String port_;
    std::vector<juce::String> forms_; ///< de la más completa a la más corta (`port_` es la primera)
    bool locked_ = false;
    bool framed_ = false;
};

/// WS-180 (b): celda del ojo del módulo: el icono del ojo sin fondo; ámbar con la ventana abierta, rojo si está sobre
/// PÁNICO u oculta, atenuado y tachado si no hay editor o no está disponible. @thread main
class ModuleEyeCell : public IconButton
{
public:
    void setInk(ModuleEyeInk ink);
    [[nodiscard]] ModuleEyeInk ink() const noexcept
    {
        return ink_;
    }
    void paint(juce::Graphics&) override;

private:
    ModuleEyeInk ink_ = ModuleEyeInk::Normal;
};

/// WS-180 (d): dibujo de trazo de un módulo (o la placa neutra con las iniciales si `sketch` es `Plate`) dentro de
/// `area`. Lo comparten el módulo del Rack y el nodo de plugin de la Cadena. `border` es el borde de control del tema;
/// `dim` atenúa (estados que no son activo ni bypass). Sin estado: no guarda nada.
void paintModuleSketch(juce::Graphics& g, juce::Rectangle<int> area, ModuleSketch sketch, const TokenSet& tokens,
                       std::uint32_t border, bool dim, const juce::String& initials);

/// WS-180 (d): rayado ámbar a 45° del módulo en bypass, recortado a `bounds` redondeado con `radius`.
void paintModuleStripes(juce::Graphics& g, juce::Rectangle<float> bounds, float radius, const TokenSet& tokens);

/// Módulo de plugin de la dirección A «Consola» (WS-180 b). Fila a todo lo alto del módulo (64 px en Normal, 76 en
/// Táctil, `ctl` + 20; compacto = `ctl`) con las celdas: LED + «ON»/«BYP» (bypass, `ctl` de ancho) · nombre, formato y
/// latencia · **identidad** (miniatura de trazo según el tipo de plugin, o placa de iniciales; `ctl` de ancho, siempre
/// y en todas las formas) · ojo (`ctl` de ancho). Hay hueco reservado para una celda «S» (solo de plugin, WS-181) entre
/// la identidad y el ojo que no se dibuja (`kModuleSoloCell`). No hay botón «⋯»: el menú sigue en la pulsación larga,
/// el clic derecho y Mayús+F10, y el «Más» del mini-panel abre el menú completo. Bypass inequívoco: rayado ámbar,
/// nombre tachado, LED hueco y «BYP». Todos los estados del catálogo; ninguno depende sólo del color (activo «ON»,
/// bypass «BYP», cargando «CARGA», fallido «FALLO», faltante «FALTA», inactivo por el límite de la edición «LÍM.»).
///
/// Gestos: un toque en la columna de identidad lanza `onOpenScreen` (abrir la pantalla del plugin, como la antigua caja
/// de iniciales); un toque en el nombre (todo su texto, que termina antes de esa columna) lanza `onActivate` (abrir o
/// cerrar el mini-panel, o abrir la pantalla de plugin si no cabe); el doble toque también `onOpenScreen`; pulsación
/// larga (500 ms) o clic derecho `onMenu`; la celda de bypass lanza `onBypass(nuevoValor)`; el ojo, `onEye`.
/// Arrastrar (WS-076): con el ratón, mover el puntero más de 8 px con el botón pulsado; con el dedo (o en densidad
/// Táctil), mantener 300 ms (el módulo se marca con un borde `accent`) y arrastrar. Ctrl+↑/↓/←/→ equivalen a mover.
///
/// Reparto (`moduleCellsFor`): prioridad de espacio nombre > bypass > identidad > ojo > «S» (si el toque en el nombre
/// abre directamente la pantalla, la identidad es opcional: nombre > bypass > ojo > identidad > «S»). El ojo exige que
/// el nombre conserve `eyeTextMin` (5/8 de `textMin`) de texto; si ni así cabe, se oculta y el indicador `openExternal`
/// tras el nombre sigue avisando de la ventana abierta.
///
/// API: `setModel`, `setForm`, `setOpen` (módulo seleccionado: borde `accent`), `setShowMode`. @thread main
class PluginCard : public DesignComponent, private juce::Timer
{
public:
    PluginCard();
    ~PluginCard() override
    {
        stopTimer();
    }

    void setModel(PluginCardModel model);
    void setForm(CardForm form);
    void setOpen(bool open);
    void setShowMode(bool show);
    /// Ronda 3: un toque en el nombre abre directamente la pantalla (el mini-panel no cabe): la columna de identidad es
    /// opcional y cede su sitio al ojo (`ModuleCellsInput::nameOpensScreen`). Por defecto `false`.
    void setNameOpensScreen(bool opensScreen);
    [[nodiscard]] bool nameOpensScreen() const noexcept
    {
        return nameOpensScreen_;
    }
    [[nodiscard]] const PluginCardModel& model() const noexcept
    {
        return model_;
    }
    [[nodiscard]] CardForm form() const noexcept
    {
        return form_;
    }
    [[nodiscard]] bool isOpen() const noexcept
    {
        return open_;
    }

    /// Alto que corresponde a la forma con las métricas actuales.
    [[nodiscard]] int preferredHeight() const;
    [[nodiscard]] static int heightFor(const LayoutMetrics& m, CardForm form) noexcept
    {
        return form == CardForm::Full ? m.cardFull : m.cardCompact;
    }

    /// Zonas del módulo con el tamaño actual (coordenadas locales).
    struct Layout
    {
        juce::Rectangle<int> bypass;   ///< celda de bypass (LED + «ON»/«BYP»)
        juce::Rectangle<int> name;     ///< celda del nombre
        juce::Rectangle<int> text;     ///< el texto dentro de la celda del nombre (sin relleno)
        juce::Rectangle<int> identity; ///< columna de identidad (siempre): un toque abre la pantalla del plugin
        juce::Rectangle<int> sketch;   ///< miniatura de trazo o placa de iniciales, centrada en la identidad
        juce::Rectangle<int> solo;     ///< WS-181: celda «S»; vacía mientras `kModuleSoloCell` esté apagada
        juce::Rectangle<int> eye;      ///< vacía si no cabe o no aplica
        std::string meta;              ///< línea de meta elegida (vacía en la forma compacta); UTF-8
        bool soloVisible = false;
        bool eyeVisible = false;
    };
    /// El reparto vigente: se recalcula al cambiar el tamaño, el modelo, la forma o el estilo (no en cada pintada).
    [[nodiscard]] const Layout& layout() const noexcept
    {
        return layout_;
    }

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    std::function<void()> onActivate;
    std::function<void()> onOpenScreen;
    std::function<void()> onMenu;
    std::function<void()> onEye; ///< WS-155: un toque en el ojo (abrir o cerrar la ventana flotante del plugin)
    std::function<void(bool)> onBypass;
    [[nodiscard]] IconButton& eyeButton() noexcept
    {
        return eyeButton_;
    }
    std::function<void(const juce::MouseEvent&)> onDragStart; ///< WS-076: empieza un arrastre (el anfitrión lo lanza)
    std::function<void()> onDragBlocked;                      ///< WS-076: intento de arrastre con SHOW activo
    std::function<void(MoveDir)> onKeyMove;                   ///< WS-076: Ctrl+flechas

    /// WS-076: la tarjeta de origen mientras dura el arrastre: hueco con contorno de trazos `lineStrong`.
    void setDragging(bool dragging);
    [[nodiscard]] bool isDragging() const noexcept
    {
        return dragging_;
    }
    /// WS-076: pulsación larga cumplida con el dedo: lista para arrastrar.
    [[nodiscard]] bool isArmed() const noexcept
    {
        return armed_;
    }
    /// Umbral de movimiento (px) para empezar el arrastre y retardo (ms) del dedo.
    static constexpr int kDragThreshold = 8;
    static constexpr int kArmMs = 300;

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    /// WS-105: en Windows la tecla Menú (VK_APPS) llega como cambio de estado, no como `keyPressed`.
    bool keyStateChanged(bool isKeyDown) override;

    /// Código de tecla de la tecla Menú (aplicaciones): VK_APPS (0x5D) con el bit de teclas extendidas de JUCE.
    static constexpr int menuKeyCode = 0x5D | 0x10000;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

protected:
    void styleChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    bool menuKeyDown_ = false;
    void timerCallback() override;
    void refreshChildren();
    [[nodiscard]] Layout computeLayout() const;
    void paintSketch(juce::Graphics& g, juce::Rectangle<int> area, bool dim) const;
    [[nodiscard]] juce::String accessibleDescription() const;

    PluginCardModel model_;
    Layout layout_;
    CardForm form_ = CardForm::Full;
    bool open_ = false;
    bool showMode_ = false;
    bool nameOpensScreen_ = false;
    bool pressed_ = false;
    bool longPressFired_ = false;
    bool dragging_ = false;
    bool dragStarted_ = false;
    bool armed_ = false;
    bool touchLike_ = false;
    ModuleBypassCell bypassButton_;
    ModuleEyeCell eyeButton_; // WS-155
};
} // namespace backlinedsp::ui
