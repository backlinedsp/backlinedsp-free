#pragma once

// Panel de edición del plugin (WS-032 a, v3 en WS-113): barra superior (volver, ◀ ▶, título, A/B, bypass,
// «Parámetros», «Flotante»), franja de pestañas con la cadena del canal y, debajo, el hueco del editor nativo del
// plugin (ADR-0003: el editor vive en el proceso motor; aquí sólo se le dan órdenes editor.*). La lista genérica de
// parámetros es sólo respaldo (plugin sin editor o rechazo del motor) y la hoja «Parámetros» sobre el editor.
// Sólo habla con IRackSource.
//
// WS-079 (v2): sección Clave en tarjetas grandes, el resto en grupos plegables con búsqueda por nombre, A/B del estado
// del plugin y "Escuchar sin plugin" (bypass mientras se mantiene pulsado).

#include "backlinedsp/ui/ChainTabs.h"
#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/EditorOwnership.h"
#include "backlinedsp/ui/EditorWindowSync.h"
#include "backlinedsp/ui/FaderGrip.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/HoldButton.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/PanelSideColumns.h"
#include "backlinedsp/ui/StateChip.h"
#include "backlinedsp/ui/StateToggle.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/PluginScreenV2Logic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace backlinedsp::ui
{
/// WS-079: forma de un control de parámetro. Fila = pin, nombre, slider y valor en una línea (grupos plegables).
/// Tarjeta = tarjeta grande de la sección Clave: nombre y estrella arriba, valor en mono grande y slider ancho.
enum class ParamForm : std::uint8_t
{
    Row,
    Card
};

// Un parámetro: nombre, slider horizontal grande y valor en texto. WS-279: sólo el mando agarra (zona invisible de al
// menos `ctl` de largo) y se arrastra sin salto; un clic o toque en la pista no cambia nada ni manda órdenes. El gesto
// begin/end de un continuo o un discreto se abre con el primer movimiento (un toque sobre el mando no manda nada); un
// interruptor emite begin, valor y end de una vez al tocar su mando. Rueda (sólo vertical, con la
// salvaguarda de `FaderGrip`): continuo 1 % del recorrido por muesca (0,1 % con Mayús), discreto un paso por muesca.
// Doble toque sobre el mando = valor por defecto (en la pista no hace nada); un interruptor conmuta al tocar su mando;
// tocar el texto lo edita; con el foco, flechas = un paso (Mayús = grueso) y Inicio = por defecto. Los de sólo lectura
// se pintan en gris como una barra (medidores de salida). Estilo v2 (tokens y Plex).
class ParamControl : public DesignComponent
{
public:
    ParamControl();
    ~ParamControl() override;

    /// `force` = también durante un gesto abierto (la fuente rechazó el cambio y manda su valor).
    void setRow(const ParamRow& row, bool force = false);
    const ParamRow& row() const noexcept
    {
        return row_;
    }

    // Lo que ocurre al interactuar; el contenedor lo conecta a IRackSource.
    std::function<void(ParamId, float)> onValue;
    std::function<void(ParamId, GesturePhase)> onGesture;
    std::function<void(ParamId)> onPinToggle; ///< WS-074

    // Acciones: las llaman los gestos del ratón/toque, las pruebas y las capturas.
    void beginGesture();
    void dragTo(float normalized); ///< nuevo valor 0..1 durante un gesto
    void endGesture();
    void tapAt(int x);     ///< gesto completo (begin, valor, end) en la posición x local
    void resetToDefault(); ///< valor por defecto (gesto completo)
    /// WS-074: pin "Clave" (estrella) junto al nombre. Sin pin el control queda como antes. No toca el audio.
    void setPinEnabled(bool enabled);
    bool pinEnabled() const noexcept
    {
        return pinEnabled_;
    }
    void togglePin(); ///< pide al contenedor fijar o quitar este parámetro como clave (`onPinToggle`)
    juce::Rectangle<int> pinBounds() const;
    void beginTextEdit();                      ///< abre el campo de texto del valor
    bool commitText(const juce::String& text); ///< aplica lo escrito; false si no es un número
    bool editingText() const noexcept;
    bool gestureOpen() const noexcept
    {
        return gestureOpen_;
    }

    // WS-079
    void setForm(ParamForm form);
    ParamForm form() const noexcept
    {
        return form_;
    }
    /// Resalta el nombre (coincide con la búsqueda).
    void setHighlighted(bool highlighted);
    bool highlighted() const noexcept
    {
        return highlighted_;
    }
    /// Alto que pide el control en su forma con las métricas actuales: `ctl` en fila; 3 · `ctl` + 2 · `gap` en tarjeta.
    int preferredHeight() const;
    static int cardHeight(const LayoutMetrics& m) noexcept
    {
        return 3 * m.ctl + 2 * m.gap;
    }
    /// Las zonas que pinta (pin, nombre, valor, slider) para la auditoría de solapes; sólo las que aplican.
    std::vector<juce::Rectangle<int>> partBounds() const;

    juce::Rectangle<int> nameBounds() const;
    juce::Rectangle<int> sliderBounds() const;
    juce::Rectangle<int> valueBounds() const;
    float valueAtX(int x) const;
    /// WS-279: valor que corresponde al CENTRO del mando en la posición local `x` (sin redondear a píxeles).
    float valueAtPos(float x) const;
    /// WS-279: centro del mando (coordenada x local) con el valor actual, y su ancho dibujado.
    float thumbCentreX() const;
    float thumbWidth() const;
    /// WS-279: ¿cae el punto en la zona de agarre (el mando ampliado a `ctl` a lo largo y la altura del carril)?
    bool inGripZone(juce::Point<float> p) const;

    bool isInteractive() const override
    {
        return !row_.param.readOnly;
    }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void moved() override;
    void visibilityChanged() override;
    void enablementChanged() override;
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
    void styleChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    friend struct FaderTestAccess;
    class Editor;
    struct Parts
    {
        juce::Rectangle<int> pin, name, slider, value;
    };
    Parts parts() const;
    void emit(float value);
    void closeTextEdit();
    bool admits(const juce::MouseEvent& e); ///< WS-279: el agarre admite este puntero (ver `FaderGrip::admit`)
    void finishDrag();                      ///< suelta el agarre y la rueda y cierra el gesto abierto

    ParamRow row_;
    ParamForm form_ = ParamForm::Row;
    bool gestureOpen_ = false;
    bool dragging_ = false;
    bool pinEnabled_ = false;
    bool highlighted_ = false;
    bool toggleOnUp_ = false;
    FaderGrip grip_{*this, FaderGrip::Axis::Horizontal, [this] { return thumbCentreX(); }};
    std::unique_ptr<Editor> editor_;
};

/// WS-079: cabecera de una sección de la lista de parámetros. La de Clave es informativa (estrella y recuento); la de
/// un grupo es un botón plegable de `ctl` de alto en todo el ancho (chevron, nombre y recuento) que lanza `onToggle`.
class SectionHeader : public DesignComponent
{
public:
    void setLabel(const juce::String& label);
    void setInfo(const juce::String& info); ///< texto secundario a la derecha («4 de 8 · por defecto»)
    void setKey(bool key);                  ///< sección Clave: estrella, sin chevron ni toque
    void setOpen(bool open);
    bool isOpen() const noexcept
    {
        return open_;
    }
    bool isKey() const noexcept
    {
        return key_;
    }
    const juce::String& label() const noexcept
    {
        return label_;
    }
    const juce::String& info() const noexcept
    {
        return info_;
    }
    bool isInteractive() const override
    {
        return !key_;
    }
    std::function<void()> onToggle;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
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
    juce::String label_, info_;
    bool key_ = false;
    bool open_ = false;
};

/// WS-079: botón de una letra o palabra corta, sin icono (el «A» y el «B»). Encendido = relleno `accent`; nunca depende
/// sólo del color: el encendido va en negrita y con relleno, y el lector de pantalla lo anuncia como pulsado.
class LetterButton : public DesignComponent
{
public:
    LetterButton()
    {
        setWantsKeyboardFocus(true);
    }
    void setText(const juce::String& text);
    void setToggled(bool toggled);
    bool isToggled() const noexcept
    {
        return toggled_;
    }
    const juce::String& text() const noexcept
    {
        return text_;
    }
    int idealWidth() const;
    bool isInteractive() const override
    {
        return true;
    }
    bool contentFits() const override
    {
        return getWidth() >= idealWidth();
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
    juce::String text_;
    bool toggled_ = false;
    bool pressed_ = false;
};

// Contenido desplazable de la UI genérica (WS-079): sección Clave en tarjetas, grupos plegables y filas de parámetros.
class ParamList : public DesignComponent
{
public:
    ParamList();
    ~ParamList() override;

    /// Reutiliza los controles mientras la lista de parámetros no cambie de estructura; si no, los rehace.
    void setState(const PluginScreenState& state, bool force = false);
    int idealHeight(int width) const;
    int controlCount() const noexcept
    {
        return static_cast<int>(controls_.size());
    }
    ParamControl* control(int index);
    ParamControl* controlFor(ParamId id);

    std::function<void(ParamId, float)> onValue;
    std::function<void(ParamId, GesturePhase)> onGesture;
    std::function<void(ParamId)> onPinToggle; ///< WS-074: pin "Clave" de una fila
    std::function<void()> onSectionsChanged;  ///< un grupo se abrió o cerró: el contenedor recalcula el alto

    /// WS-074: enseña el pin "Clave" en todas las filas (necesita perfil de biblioteca y un plugin identificable).
    void setPinEnabled(bool enabled);

    // ---- WS-079
    /// Dónde se guarda qué grupos están abiertos (lo posee quien llama, por plugin). nullptr = valores por defecto.
    void setOpenState(GroupOpenState* state);
    /// Búsqueda normalizada (`normalizeSearch`). No vacía: sólo se ven los parámetros que coinciden y sus grupos van
    /// abiertos; vacía: todo como estaba.
    void setFilter(const std::string& normalizedQuery);
    const std::string& filter() const noexcept
    {
        return filter_;
    }
    int matchCount() const noexcept;
    int visibleControlCount() const noexcept;
    int sectionCount() const noexcept
    {
        return static_cast<int>(sections_.size());
    }
    bool sectionIsKey(int index) const;
    bool sectionIsOpen(int index) const;
    juce::String sectionLabel(int index) const;
    SectionHeader* sectionHeader(int index);
    /// Abre o cierra el grupo `index` (la sección Clave no se pliega). false si no es un grupo.
    bool toggleSection(int index);
    /// "Abrir todo" / "Cerrar todo".
    void setAllOpen(bool open);
    bool allOpen() const;
    bool hasGroups() const;
    int keyColumns() const noexcept
    {
        return keyColumns_;
    }
    /// Texto de la sección Clave («4 de 8 · por defecto»); lo pone el contenedor.
    void setKeyInfo(const juce::String& info);
    void relayout();

    bool isInteractive() const override
    {
        return false;
    }
    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    struct Section
    {
        enum class Kind : std::uint8_t
        {
            Plain, ///< sin cabecera (un solo grupo sin nombre y sin Clave)
            Key,
            Group
        };
        Kind kind = Kind::Plain;
        std::string name;   ///< nombre del grupo en el estado ("" = sin grupo)
        juce::String label; ///< lo que se enseña («General» para el vacío)
        int first = 0;
        int count = 0;
        bool defaultOpen = false;
    };
    struct Layout
    {
        std::vector<juce::Rectangle<int>> header;  ///< por sección; vacío si no se muestra
        std::vector<juce::Rectangle<int>> panel;   ///< fondo de un grupo abierto
        std::vector<juce::Rectangle<int>> control; ///< por control
        std::vector<bool> shown;                   ///< por control
        int keyColumns = 1;
        int height = 0;
    };
    Layout computeLayout(int width) const;
    bool matches(int controlIndex) const;
    bool sectionOpen(const Section& s) const;
    int sectionMatches(const Section& s) const;
    void layoutRows();

    bool pinEnabled_ = false;
    std::string filter_;
    juce::String keyInfo_;
    GroupOpenState* open_ = nullptr;
    GroupOpenState ownOpen_;
    std::vector<Section> sections_;
    std::vector<std::unique_ptr<ParamControl>> controls_;
    std::vector<std::unique_ptr<SectionHeader>> headers_;
    std::vector<juce::Rectangle<int>> panels_;
    int keyColumns_ = 1;
};

class PluginScreen : public WsComponent
{
public:
    explicit PluginScreen(IRackSource& source);
    ~PluginScreen() override;

    /// Muestra ese plugin. `refresh()` lee el estado. WS-113: si el plugin tiene editor, envía `editor.open` sin marco
    /// sobre el hueco en cuanto el estado y el tamaño lo permiten (el editor es la vista; no hay preferencia).
    /// `userGesture`: la entrada nació de un gesto del usuario (abrir desde el Rack, ◀ ▶, pestaña, añadir); sólo
    /// entonces se pide traer la ventana del editor al primer plano. Restaurar una sesión pasa false.
    void showPlugin(PluginId plugin, bool userGesture = true);
    PluginId plugin() const noexcept
    {
        return plugin_;
    }
    /// Relee el estado de la fuente. Si el plugin ya no existe llama a `onClose`.
    void refresh();
    const PluginScreenState& state() const noexcept
    {
        return state_;
    }

    // Acciones: las llaman los botones, las acciones de captura y las pruebas.
    bool goPrevious(); ///< ◀ : slot anterior o, en el extremo, último del canal anterior
    bool goNext();     ///< ▶
    void toggleBypass();
    /// `editor.open` con el hueco bajo la barra. `fromTouch`: la orden nace de un toque (sólo entonces se pide traer
    /// la ventana al primer plano).
    void openEditor(bool fromTouch);
    void close(); ///< "Volver": oculta el editor si estaba visible y avisa a `onClose`
    /// Oculta el editor nativo si estaba visible, sin avisar a `onClose` (la vista que aloja la pantalla cambia de
    /// pantalla y no debe dejar una ventana del motor flotando encima).
    void releaseEditor();
    /// WS-234: el usuario ve la pantalla de verdad: ella y todos sus padres están visibles (no exige ventana nativa:
    /// `isShowing()` sí, y las pruebas sin ventana no la tienen).
    [[nodiscard]] bool userSees() const noexcept;
    /// WS-235: lo que se sabe de si el usuario ve la pantalla: sí, no, o no se sabe (ventana nativa recreándose).
    enum class ViewState
    {
        Seen,
        Hidden,
        Unknown
    };
    [[nodiscard]] ViewState viewState() const noexcept;
    /// WS-234: la pantalla deja de mostrarse sin pasar por «Volver» (la oculta su padre o alguien la oculta a pelo):
    /// suelta su editor por el MISMO camino que `releaseEditor` (sin duplicar `editor.hide`) y recuerda que lo quería.
    void suspendEditor();
    /// WS-234: la pantalla vuelve a mostrarse tras `suspendEditor`: reabre su editor como al entrar.
    void resumeAfterShow();
    /// WS-234: defensa en producción. Si el motor publica el editor INCRUSTADO de este plugin como visible y la
    /// pantalla no se está mostrando (estado imposible: sería una ventana sobre el Rack sin forma de quitarla), manda
    /// `editor.hide` una vez y lo registra. Lo llama quien recibe los cambios del motor.
    void guardHiddenEditor();
    void scrollTo(int y); ///< desplazamiento vertical de la UI genérica

    // ---- WS-092: editor nativo incrustado en el hueco, sin marco y siguiendo a la ventana
    /// El usuario quiere ver el editor propio de este plugin (por defecto sí, mientras tenga editor y no se haya
    /// pasado a flotante).
    bool editorWanted() const noexcept
    {
        return wantEditor_;
    }
    /// El cuerpo es el hueco del editor: abierto, abriéndose o oculto sólo por minimizar la ventana, y sin rechazo del
    /// motor, ni hoja «Parámetros» abierta ni ventana flotante. Entonces no se pinta la UI genérica.
    bool editorBodyActive() const noexcept;
    /// El editor está visible pegado al hueco (el que se sigue y se coloca en el orden Z).
    bool editorDocked() const noexcept;
    /// Sustituye la colocación del orden Z (pruebas: doble). Por defecto, la del sistema. WS-242: la pantalla se apunta
    /// a sus avisos (`setEventHandler`) y se desapunta de la anterior y al destruirse.
    void setWindowSync(std::shared_ptr<EditorWindowSync> sync);
    /// WS-123: dueño de la ventana del editor y mitigación «soltar y recuperar» (lo posee quien monta la pantalla;
    /// nullptr = sin dueño: sólo el respaldo de WS-092, `placeBelow` y sondeo). Con dueño, `editor.open` y
    /// `editor.show` de una ventana oculta llevan `ownerWindow`; con la dueña publicada (`state().editorWindow.owner` =
    /// HWND de la app) no hay `placeBelow` ni sondeo de 250 ms y minimizar la app no manda `editor.hide`.
    void setEditorOwnership(EditorOwnership* ownership);
    /// WS-123: el editor del hueco tiene a la app como dueña publicada y el acoplamiento está activo.
    [[nodiscard]] bool editorOwned() const;
    /// WS-123: el temporizador de 250 ms del respaldo está en marcha (sólo pruebas).
    [[nodiscard]] bool watching() const;
    /// Coloca la ventana de la app justo debajo de la del editor (`EditorWindowSync::placeBelow` con el handle de
    /// `result.window`). false si no hay editor pegado o no se conoce el handle.
    bool syncZOrder();
    /// Envía ya `editor.show {bounds, display, fullscreen:false}` si el hueco cambió desde el último envío. Lo normal
    /// es que lo dispare un temporizador de 16 ms tras mover o redimensionar la ventana (como mucho un envío por
    /// fotograma y uno final al soltar); las pruebas lo llaman a mano.
    void flushFollow();
    /// Hay un cambio de hueco pendiente de enviar.
    bool followPending() const noexcept
    {
        return followDirty_;
    }
    /// La ventana de la app se minimizó (true) o se restauró (false): `editor.hide` / `editor.show` con el hueco
    /// actual.
    void windowMinimised(bool minimised);
    /// WS-114 (b), CA-b7: una capa de la app (Ajustes, paleta, diálogo de cierre, emparejado) se dibuja sobre el panel.
    /// El editor nativo es una ventana del motor por encima de la app, así que la capa quedaría debajo: con `true` se
    /// envía `editor.hide` (nunca `editor.close`) y el editor no se reabre solo; con `false` vuelve con `editor.show` y
    /// el hueco RECALCULADO (la densidad, el tamaño de texto o el tema pudieron cambiar con la capa abierta). Las
    /// ventanas flotantes no se ocultan (sólo al minimizar).
    void setCovered(bool covered);
    [[nodiscard]] bool covered() const noexcept
    {
        return covered_;
    }
    /// WS-229 (a): la biblioteca de plugins (la misma `PluginLibraryView` del Rack) está abierta como lateral derecho
    /// DENTRO de esta pantalla. La pantalla sigue abierta; el editor nativo (una ventana del motor, por encima de los
    /// componentes) se oculta con `editor.hide` mientras tanto, igual que bajo una capa de la app, y vuelve al cerrar.
    /// Un velo transparente bajo la cabecera recoge el toque fuera del lateral (`onLibraryDismissed`).
    /// `restoreEditor = false` (al navegar a otro plugin) no reabre el editor del anterior.
    void setLibraryOpen(bool open, bool restoreEditor = true);
    [[nodiscard]] bool libraryOpen() const noexcept
    {
        return libraryOpen_;
    }
    /// Hueco del lateral en coordenadas de esta pantalla: a la derecha, bajo la cabecera, del ancho del cajón del Rack.
    [[nodiscard]] juce::Rectangle<int> librarySideBounds() const;
    /// Zona del mensaje central del estado vacío: con el lateral abierto, sólo el ancho que queda libre a su izquierda.
    [[nodiscard]] juce::Rectangle<int> emptyMessageArea() const;
    juce::Component& libraryScrim() noexcept ///< pruebas: el velo que recoge el toque fuera del lateral
    {
        return scrim_;
    }
    /// La pantalla cierra el lateral por su cuenta (Volver, cambiar de plugin o de canal, ocultarse, Esc, toque fuera):
    /// el contenedor lo cierra sin añadir nada.
    std::function<void()> onLibraryDismissed;
    /// Tras cerrar el lateral sin reabrir el editor (`restoreEditor = false`): si no se entró en otro plugin, vuelve el
    /// editor del actual (`editor.open` sobre la ventana oculta, como al cerrar la hoja «Parámetros»).
    void resumeEditor();
    /// El editor del hueco está oculto por una capa.
    [[nodiscard]] bool hiddenByCover() const noexcept
    {
        return hiddenByCover_;
    }
    /// Pruebas: hay un `editor.open` enviado sin respuesta todavía (el cuerpo ya es el hueco, sin parpadear la
    /// genérica).
    bool editorPending() const noexcept
    {
        return editorPending_;
    }
    /// Pruebas y capturas: con `false` ninguna orden `editor.*` pide el primer plano aunque nazca de un toque (una
    /// ventana de prueba nunca debe robárselo al usuario). Por defecto true.
    void setForegroundRequests(bool allowed) noexcept
    {
        foregroundRequests_ = allowed;
    }
    /// Pruebas y capturas con ventanas reales: con `false` el editor no se abre solo al entrar (por defecto true);
    /// al volver a `true` se abre si estaba pendiente. Permite comprobar el primer plano antes de cada apertura.
    void setAutoOpenAllowed(bool allowed);
    /// Sólo pruebas (WS-068 b): índice de `display` que se envía en vez del de las pantallas reales de JUCE (el motor
    /// de prueba tiene pantallas virtuales con otra lista). -1 = el comportamiento normal.
    void setDisplayOverride(int display) noexcept
    {
        displayOverride_ = display;
    }
    /// Aviso sobre la UI genérica cuando el motor rechazó abrir el editor de un plugin que dice tenerlo ("" = ninguno)
    /// (WS-032 b).
    juce::String bannerText() const;
    juce::Rectangle<int> bannerBounds() const noexcept
    {
        return banner_;
    }
    /// WS-139: nota discreta de una línea sobre la lista genérica cuando el plugin no tiene editor propio (vacía si no
    /// aplica). No es el banner: WS-092 decidió que un plugin sin editor no muestra aviso.
    juce::String noEditorNoteText() const;
    juce::Rectangle<int> noEditorNoteBounds() const noexcept
    {
        return noEditorNote_;
    }

    // ---- WS-113: panel de edición v3
    /// Modo desde el que se abre el panel (Esc o Atrás vuelven a él). Lo fija quien abre el panel antes de
    /// `showPlugin`.
    void setOrigin(PanelOrigin origin) noexcept
    {
        origin_ = origin;
        if (nav_.open())
            nav_.setOrigin(origin);
    }
    [[nodiscard]] PanelOrigin origin() const noexcept
    {
        return nav_.open() ? nav_.origin() : origin_;
    }
    [[nodiscard]] const PanelNav& nav() const noexcept
    {
        return nav_;
    }
    /// Ventanas flotantes (las posee quien monta la pantalla; nullptr = sin ventanas flotantes).
    void setFloatingEditors(FloatingEditors* floats);
    /// Pestaña: cambia al plugin de esa pestaña (`editor.hide` del anterior, nunca `editor.close`).
    bool switchToPlugin(PluginId plugin);
    /// Selector de canal: cambia al plugin del mismo slot (o el último) del canal elegido. false si está vacío.
    bool switchToChannel(ChannelId channel);
    /// WS-226: entra en un canal SIN plugins («Sin plugins»): las columnas de entrada y de salida funcionan y el centro
    /// ofrece «+ Añadir plugin». Con el canal ya con plugins, entra en el primero; si no existe, llama a `onClose`.
    void showEmptyChannel(ChannelId channel, bool userGesture = true);
    /// WS-226: la pantalla enseña un canal sin plugins (no hay `plugin()`).
    [[nodiscard]] bool emptyMode() const noexcept
    {
        return state_.valid && state_.emptyChannel;
    }
    [[nodiscard]] ChannelId emptyChannel() const noexcept
    {
        return emptyChannel_;
    }
    /// WS-226: «+ Añadir plugin» del estado vacío (pruebas y capturas).
    WsButton& addFirstButton() noexcept
    {
        return addFirst_;
    }
    /// «+»: pide añadir un plugin detrás del activo (la biblioteca la abre quien monta la pantalla).
    void requestAddAfter();
    /// «Parámetros»: hoja con la lista genérica sobre el editor (`editor.hide`); al cerrarla se restaura el editor.
    void openParamsSheet();
    void closeParamsSheet();
    bool paramsSheetOpen() const noexcept
    {
        return paramsSheet_;
    }
    /// «Flotante»: el editor pasa a una ventana nativa a tamaño natural que persiste. Con ventana ya flotante, la
    /// vuelve al hueco.
    void floatEditor(bool fromTouch);
    /// «Traer al hueco»: cierra la ventana flotante y abre el editor en el hueco.
    void dockFloating();
    /// Este plugin tiene ventana flotante abierta.
    bool floatingNow() const;
    /// Cambió el conjunto de ventanas flotantes (lo avisa `FloatingEditors`).
    void floatingChanged();
    /// El panel muestra la lista genérica como vista principal (respaldo: sin editor o con rechazo del motor).
    bool showsFallback() const noexcept;
    /// La lista genérica está a la vista: de respaldo o como hoja «Parámetros» sobre el editor.
    bool showsParamList() const noexcept;
    /// Cómo cabe el editor en el hueco según el motor (`editors[id].scale|clipped`).
    FitState editorFit() const noexcept;
    ChainTabsBar& tabsBar() noexcept
    {
        return tabs_;
    }
    juce::Rectangle<int> stripBounds() const noexcept
    {
        return strip_;
    }
    WsButton& dockBackButton() noexcept
    {
        return dockBack_;
    }
    IconButton& paramsButton() noexcept
    {
        return params_;
    }
    IconButton& floatButton() noexcept
    {
        return float_;
    }
    /// «Cerrar todas»: aparece en la barra con alguna ventana flotante abierta.
    IconButton& closeAllButton() noexcept
    {
        return closeAll_;
    }
    /// WS-139: botón «…» y plan de la fila única (pruebas y capturas).
    IconButton& moreButton() noexcept
    {
        return more_;
    }
    const PanelBarPlan& barPlan() const noexcept
    {
        return barPlan_;
    }
    std::function<void()> onCloseAllFloating; ///< el contenedor cierra todas las ventanas flotantes
    std::function<void()> onAddAfter;         ///< «+»: el contenedor abre la biblioteca para añadir detrás del activo
    std::function<void()> onFloatChanged;     ///< una ventana flotante se abrió, cerró o volvió al hueco
    /// Colocación que se envía al abrir el editor: `bounds` = cuerpo de la pantalla en coordenadas de pantalla.
    EditorPlacement editorPlacement() const;
    juce::Rectangle<int> bodyBounds() const noexcept
    {
        return body_;
    }

    // ---- WS-209 (b): columna derecha del canal (niveles, fader y mute)
    /// La columna del canal del plugin mostrado (pruebas y capturas). Siempre existe; sin plugin válido queda vacía.
    PanelChannelColumn& channelColumn() noexcept
    {
        return channelColumn_;
    }
    /// Su sitio en la pantalla: a la derecha del hueco, a todo el alto del cuerpo (`2·ctl + gap` de ancho).
    juce::Rectangle<int> channelColumnBounds() const noexcept
    {
        return channelColumnArea_;
    }
    // ---- WS-214: franja de entrada (ganancia de entrada de la cadena) a la izquierda de la cadena
    /// La franja de entrada (pruebas y capturas): fader vertical de la ganancia de entrada con su medidor. Sólo existe
    /// con un motor que publica las claves (`stageGainsKnown`) y con la columna de la cadena desplegada.
    PanelInputStrip& inputStrip() noexcept
    {
        return inputStrip_;
    }
    [[nodiscard]] juce::Rectangle<int> inputStripBounds() const noexcept
    {
        return inputStripArea_;
    }
    /// ¿Hay franja ahora? (el motor publica las claves y la columna de la cadena está desplegada)
    [[nodiscard]] bool inputStripShown() const noexcept
    {
        return !inputStripArea_.isEmpty();
    }
    /// ¿Se están pidiendo ahora los medidores de etapa a la fuente? (sólo con la pantalla a la vista y la franja
    /// puesta)
    [[nodiscard]] bool stageMetersWanted() const noexcept
    {
        return stageMetersWanted_;
    }
    // ---- WS-209 (c): columna izquierda (la cadena del canal en tarjetas)
    PanelChainColumn& chainColumn() noexcept
    {
        return chainColumn_;
    }
    juce::Rectangle<int> chainColumnBounds() const noexcept
    {
        return chainColumnArea_;
    }
    /// Preferencia del usuario (guardada): la columna izquierda plegada a mano.
    [[nodiscard]] bool sideCollapsed() const noexcept
    {
        return sideCollapsed_;
    }
    /// Preferencia del usuario (guardada): la columna del canal plegada a mano.
    [[nodiscard]] bool channelCollapsed() const noexcept
    {
        return channelCollapsed_;
    }
    /// Lo que se está pintando ahora (a mano o plegada sola): las dos columnas y por qué.
    [[nodiscard]] const SideFoldDecision& foldDecision() const noexcept
    {
        return fold_;
    }
    /// «‹‹» / «››» de la cadena: un toque del usuario. Desplegada -> plegada y se guarda; plegada a mano -> desplegada
    /// y se guarda; plegada SOLA -> desplegada sólo para este plugin (no se guarda; el editor se verá reducido). Un
    /// paso, sin animación; con el editor visible manda **un** `editor.show` con el hueco nuevo.
    void toggleSideFold();
    /// Lo mismo para la columna del canal.
    void toggleChannelFold();
    void setChannelCollapsed(bool collapsed);
    std::function<void(bool)> onChannelCollapsedChanged; ///< un toque del usuario plegó o desplegó la columna del canal
    /// Preferencia «Miniaturas de los plugins»: con No no se pide ninguna miniatura (dibujo de familia).
    void setShowThumbnails(bool show);
    /// Preferencia guardada de plegado (la lee al montarse; no la escribe: eso lo hace `onSideCollapsedChanged`).
    void setSideCollapsed(bool collapsed);
    std::function<void(bool)> onSideCollapsedChanged; ///< un toque del usuario plegó (true) o desplegó (false)

    // ---- WS-219 (a): ancho de las columnas de fader ----------------------------------------------------------------
    /// Tamaños guardados (0 de serie, 1 medio, 2 grande) de Normal y de Táctil; los valores raros valen 0. No escribe
    /// nada.
    void setFaderSizes(int normal, int touch);
    /// Tamaño vigente en la densidad actual y los píxeles de más que le corresponden (mientras se arrastra el borde,
    /// los del puntero).
    [[nodiscard]] int faderSize() const noexcept;
    [[nodiscard]] int faderExtra() const noexcept;
    /// Un gesto del usuario (borde, doble toque, flechas) fija el tamaño de la densidad actual: recoloca, manda UN
    /// `editor.show` y avisa por `onFaderSizeChanged` si cambió.
    void setFaderSize(int size);
    /// Cancela un arrastre del borde en curso y vuelve al tamaño guardado (el plegado automático se recalcula).
    void cancelFaderDrag();
    std::function<void(bool, int)> onFaderSizeChanged; ///< (¿Táctil?, tamaño) tras un gesto del usuario
    [[nodiscard]] FaderResizeEdge& stripEdge() noexcept
    {
        return stripEdge_;
    }
    [[nodiscard]] FaderResizeEdge& channelEdge() noexcept
    {
        return channelEdge_;
    }

    /// Alimenta los medidores de la columna con los niveles de la fuente. `RackView` lo llama a 30 Hz sólo con la
    /// pantalla visible; con la pantalla oculta no hace nada.
    void updateMeters();

    /// Alto de la barra superior (WS-091): `ctl + 2·barPad` como las barras del Rack (60 px en Normal y 72 en Táctil
    /// con el texto normal). Los botones miden `ctl` (WS-059: 44 px en Normal y 56 px en Táctil).
    static int headerHeight(Density d) noexcept
    {
        const auto m = layoutFor(d, currentTextScale());
        return m.ctl + 2 * m.barPad;
    }
    juce::Rectangle<int> headerBounds() const noexcept
    {
        return header_;
    }

    // ---- WS-074: parámetros clave. Preferencia de UI por tipo de plugin guardada en `LibraryPrefs`; se edita también
    // en modo SHOW (no toca el audio ni la sesión). Sin prefs no hay pines y la lista queda como en WS-032.
    void setLibraryPrefs(LibraryPrefs* prefs);
    /// Fija o quita el parámetro como clave (actualiza el perfil al instante; tope de 8, sale el más antiguo).
    /// false si no hay perfil, el parámetro no existe o el plugin no se puede identificar.
    bool toggleKeyParam(ParamId param);
    /// "Restablecer claves": vuelve a la heurística. false si no había perfil del usuario.
    bool resetKeyParams();
    /// Hay perfil del usuario para este tipo de plugin.
    bool keyParamsCustom() const;
    /// Hay pines (perfil disponible y plugin identificable).
    bool keyPinsAvailable() const noexcept;
    WsButton& resetKeysButton() noexcept
    {
        return resetKeys_;
    }
    juce::Rectangle<int> keyStripBounds() const noexcept
    {
        return keyStrip_;
    }

    // ---- WS-079: pantalla v2
    /// Búsqueda de parámetro por nombre (sin tildes ni mayúsculas). Vacía = todo. Despliega los grupos con
    /// coincidencias.
    void setSearch(const juce::String& text);
    juce::String searchText() const;
    /// "Abrir todo" / "Cerrar todo" de los grupos.
    void openAllGroups(bool open);
    /// A/B del estado del plugin (en memoria, por plugin; no se guarda en la sesión; vale en SHOW). `switchAb` manda en
    /// bloque los `param.set` de los parámetros que difieren (con `param.gesture` begin/end); la rampa la pone el
    /// motor.
    bool switchAb(AbSlot slot);
    bool copyAToB();
    AbSlot abActive() const;
    bool abHasB() const;
    int abDifferences() const;
    /// "Escuchar sin plugin": `listenPress` pone el bypass (con rampa del motor) y `listenRelease` lo quita. No hace
    /// nada si el plugin ya estaba en bypass. No cambia el estado de bypass guardado: al soltar vuelve a donde estaba.
    /// WS-220 (b): con un motor que publica `plugins.<id>.listenBypass` es la orden momentánea `plugin.listenBypass`
    /// (renovada cada 500 ms, soltada una sola vez; no edita la sesión); con uno anterior, `plugin.bypass` como
    /// siempre.
    bool listenPress();
    void listenRelease();
    bool listening() const noexcept
    {
        return hold_.engaged();
    }

    HoldButton& listenButton() noexcept
    {
        return listen_;
    }
    LetterButton& abButton(AbSlot slot) noexcept
    {
        return slot == AbSlot::A ? abA_ : abB_;
    }
    IconButton& copyAbButton() noexcept
    {
        return copyAb_;
    }
    IconButton& openAllButton() noexcept
    {
        return openAll_;
    }
    IconButton& clearSearchButton() noexcept
    {
        return clearSearch_;
    }
    juce::TextEditor& searchEditor() noexcept
    {
        return search_;
    }
    StateChip& abChip() noexcept
    {
        return abChip_;
    }
    StateChip& bypassChip() noexcept
    {
        return bypassChip_;
    }
    StateChip& showChip() noexcept
    {
        return showChip_;
    }
    StateChip& noEditorChip() noexcept
    {
        return noEditorChip_;
    }
    juce::Rectangle<int> toolsBounds() const noexcept
    {
        return tools_;
    }

    // Consulta (pruebas y capturas)
    ParamList& paramList() noexcept
    {
        return list_;
    }
    IconButton& backButton() noexcept
    {
        return back_;
    }
    IconButton& previousButton() noexcept
    {
        return previous_;
    }
    IconButton& nextButton() noexcept
    {
        return next_;
    }
    /// «Editor»: sólo aparece cuando el motor rechazó el editor (reintentar); el editor no se alterna con la lista.
    IconButton& editorButton() noexcept
    {
        return editor_;
    }
    /// WS-091: botón «B» de la barra (antes `StateToggle`); `isActive()` sigue valiendo como alias de `isToggled()`.
    IconButton& bypassToggle() noexcept
    {
        return bypass_;
    }
    /// El editor está visible en el hueco (no una ventana flotante).
    bool showsEditorMarker() const noexcept
    {
        return state_.valid && state_.hasEditor && state_.editor == EditorStatus::Visible && !floatingNow();
    }
    const juce::String& statusText() const noexcept
    {
        return status_;
    }

    std::function<void()> onClose;
    std::function<void(PluginId)> onNavigated; ///< tras ◀ ▶: el plugin mostrado cambió
    std::function<void(CommandResult, const juce::String&)> onResult;
    std::function<void(const juce::String&, NoticeClass)> onStatus;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override; // WS-235: anota si la pantalla ha tenido ventana nativa alguna vez

protected:
    void styleChanged() override;

private:
    void beginListening();
    void endListening();
    const AbState& abState() const;
    void layoutStrip(juce::Rectangle<int> area);
    void showMoreMenu(); ///< WS-139: menú «…» con lo que no cabe en la fila
    void layoutTools(juce::Rectangle<int> area);
    void updateTools();
    void updateIdentityChips();
    void updateTabs();
    void sendBlock(const std::vector<ParamChange>& changes);
    void releaseListening();
    AbState& abState();
    bool navigate(const std::optional<PluginNeighbour>& target);
    void report(CommandResult result, const juce::String& okText = {});
    void updateButtons();
    void say(const juce::String& text, NoticeClass cls);

    IRackSource& source_;
    PluginId plugin_;
    PluginScreenState state_;
    bool foregroundRequests_ = true;
    bool autoOpenAllowed_ = true;
    // WS-113
    PanelNav nav_;
    PanelOrigin origin_ = PanelOrigin::Rack;
    FloatingEditors* floats_ = nullptr;
    bool paramsSheet_ = false;    ///< hoja «Parámetros» abierta sobre el editor
    bool hiddenForSheet_ = false; ///< el editor se ocultó al abrir la hoja (hay que restaurarlo al cerrarla)
    bool floatShown_ = false;     ///< la última composición mostró el marcador de ventana flotante
    juce::Rectangle<int> strip_;
    // WS-092
    class SyncHooks;
    friend class SyncHooks;
    std::unique_ptr<SyncHooks> hooks_;
    std::shared_ptr<EditorWindowSync> windowSync_;
    // WS-123
    class OwnerListener;
    friend class OwnerListener;
    EditorOwnership* ownership_ = nullptr;
    std::unique_ptr<OwnerListener> ownerListener_;
    [[nodiscard]] EditorFocus ownedFocus(bool bringToFront = false) const;
    [[nodiscard]] bool appMinimised() const;
    bool reopenOwned(PluginId plugin);
    void ownershipChanged();
    bool wantEditor_ = false;          ///< el usuario quiere el editor propio de este plugin
    mutable bool everHadPeer_ = false; ///< WS-235: algún padre tuvo ventana nativa: en producción no hay excepción
    bool dockedByUs_ = false;          ///< WS-235: este plugin se abrió/mostró incrustado desde esta pantalla
    bool suspendedWant_ = false;       ///< WS-234: lo quería cuando la pantalla dejó de mostrarse (`suspendEditor`)
    bool hideInFlight_ = false;        ///< WS-234: se mandó `editor.hide` y el motor aún no publicó otro estado
    bool guardFired_ = false;          ///< WS-234: la defensa ya mandó su `editor.hide` en este episodio
    juce::uint32 hideInFlightMs_ = 0;
    void dropEditor();             ///< WS-234: `editor.hide` si está visible o abriéndose + `releaseEditorState`
    bool autoOpenDone_ = false;    ///< la apertura automática de este plugin ya se intentó
    bool autoOpenFromUser_ = true; ///< la entrada nació de un gesto (para `bringToFront`)
    bool editorPending_ = false;   ///< `editor.open` enviado y sin estado Visible ni rechazo
    bool hiddenByWindow_ = false;  ///< ocultado por minimizar o por ocultar la ventana
    bool covered_ = false;         ///< WS-114 (b): el editor del hueco debe estar oculto (capa de la app o biblioteca)
    bool appCovered_ = false;      ///< WS-114 (b): hay una capa de la app sobre el panel
    bool libraryOpen_ = false;     ///< WS-229 (a): el lateral de la biblioteca está abierto
    void applyCover();
    /// ÚNICO camino de cierre iniciado por la pantalla (Esc, tocar fuera, Volver, cambiar de plugin o de canal,
    /// ocultarse, SHOW, pérdida de conexión): pasa por `setLibraryOpen(false, restoreEditor)`. `restoreEditor = true`
    /// (Esc, fuera, SHOW, conexión) vuelve a mostrar el editor del plugin actual; `false` (navegar o salir) no reabre
    /// el del anterior.
    void dismissLibrary(bool restoreEditor = true);
    std::uint64_t libraryEpoch_ = 0; ///< `connectionEpoch()` al abrir el lateral: si cambia, el lateral se cierra
    struct LibraryScrim : juce::Component
    {
        std::function<void()> onTap;
        void mouseDown(const juce::MouseEvent&) override
        {
            if (onTap)
                onTap();
        }
    };
    LibraryScrim scrim_;
    bool hiddenByCover_ = false; ///< WS-114 (b): el editor del hueco se ocultó por esa capa (se restaura al quitarla)
    bool followDirty_ = false;
    bool hasLastPlacement_ = false;
    EditorPlacement lastPlacement_;
    std::int64_t zHandle_ = 0; ///< el handle del editor al que se colocó la app por última vez
    juce::uint32 pendingSince_ = 0;
    void tryAutoOpen();
    void scheduleFollow();
    void updateWatch();
    void pollWindow();
    void onShowingChanged();
    void onFocusChanged();
    void onSystemWindowEvent(EditorWindowSync::SystemEvent event); ///< WS-242: aviso del sistema (macOS)
    void connectWindowSync(); ///< WS-242: apunta la pantalla a los avisos de `windowSync_`
    void releaseEditorState();
    int displayOverride_ = -1;
    juce::Rectangle<int> banner_, noEditorNote_;
    juce::String status_;

    // WS-091: la barra usa los componentes v2 (iconos propios, tokens y Plex).
    IconButton back_, previous_, next_, bypass_, editor_, params_, float_, closeAll_, more_;
    PanelBarPlan barPlan_;                                           ///< WS-139: reparto de la fila única
    bool wantAb_ = false, wantCloseAll_ = false, wantRetry_ = false; ///< WS-139: piezas que aplican (haya o no sitio)
    ChainTabsBar tabs_; ///< WS-113: selector de canal, pestañas de la cadena y «+»
    WsButton dockBack_{tr("app.plugin.bar.dockBack")};
    bool barLabels_ = true; ///< Volver, Parámetros y Flotante con rótulo; false = sólo icono (ventana estrecha)
    juce::Viewport viewport_;
    ParamList list_;

    // WS-074: parámetros clave
    LibraryPrefs* prefs_ = nullptr;
    std::vector<ParamView> detailParams_; ///< parámetros sin filtrar de la última lectura (para fijar y resolver)
    std::optional<PluginKey> keyOfPlugin_;
    WsButton resetKeys_{tr("app.plugin.bar.resetKeys")};
    juce::Rectangle<int> keyStrip_;

    // WS-079
    HoldButton listen_;
    LetterButton abA_, abB_;
    IconButton copyAb_, openAll_, clearSearch_;
    TextField search_;
    StateChip abChip_, bypassChip_, showChip_, noEditorChip_;
    HoldBypass hold_;
    std::unordered_map<std::uint32_t, AbState> abByPlugin_;
    std::unordered_map<std::uint32_t, GroupOpenState> openByPlugin_;
    std::string searchNormalized_;
    juce::String toolsSig_;
    juce::Rectangle<int> chipsArea_, tools_, searchIcon_;
    bool toolsTwoRows_ = false;

    juce::Rectangle<int> header_, titleArea_, body_;
    ChannelId emptyChannel_;                           ///< WS-226: canal sin plugins mostrado
    WsButton addFirst_{tr("app.plugin.bar.addFirst")}; ///< WS-226: el botón del estado vacío
    void refreshEmpty();

    // WS-214: al final del bloque
    PanelInputStrip inputStrip_;
    juce::Rectangle<int> inputStripArea_;
    bool stageKnown_ = false; ///< el motor publica las ganancias de etapa para el canal mostrado
    bool stageMetersWanted_ = false;
    void applyStrip(float db);
    void updateStageMeterDemand();
    void refreshStageKnown();
    // WS-209 (b): al final para no mover los miembros anteriores (cabecera compartida)
    PanelChannelColumn channelColumn_;
    juce::Rectangle<int> channelColumnArea_;
    // WS-219 (a): bordes de arrastre y tamaño de las columnas de fader (al final: cabecera compartida)
    FaderResizeEdge stripEdge_{FaderResizeEdge::Side::GrowsRight};
    FaderResizeEdge channelEdge_{FaderResizeEdge::Side::GrowsLeft};
    int faderSizeNormal_ = 0, faderSizeTouch_ = 0;
    int faderDragExtra_ = -1; ///< px de más que sigue al puntero mientras se arrastra (-1 = no se arrastra)
    void wireFaderEdges();
    // WS-219 (b3): renovación de «Escuchar entrada» cada `kInputListenRenewMs` desde el hilo de mensajes (nunca el de
    // red)
    struct ListenRenew : juce::Timer
    {
        std::function<void()> onTick;
        void timerCallback() override
        {
            if (onTick)
                onTick();
        }
    };
    ListenRenew listenRenew_;
    // WS-220 (b): el mismo temporizador renueva «Escuchar entrada» (`inputRenew_`) y «Escuchar sin plugin»
    // (`pluginRenew_`, sólo si la escucha es la orden momentánea `plugin.listenBypass`); corre mientras haya alguna.
    bool inputRenew_ = false;
    bool pluginRenew_ = false;
    bool listenViaOrder_ = false; ///< la escucha mantenida usa `plugin.listenBypass` (no `plugin.bypass`)
    PluginId listenPlugin_;       ///< el plugin cuya escucha mantiene esta pantalla
    std::uint64_t pluginEpoch_ = 0, inputEpoch_ = 0; ///< conexión en la que empezó cada escucha mantenida
    void syncListenTimer();
    void renewPluginListen();
    [[nodiscard]] bool listenOn() const;
    ChannelId listenChannel_;
    void doLayout();
    bool inLayout_ = false, relayoutPending_ = false;
    ChannelId faderDragChannel_; ///< el canal con el que empezó el arrastre en curso
    void refreshChannelColumn();
    // WS-209 (c)
    PanelChainColumn chainColumn_;
    juce::Rectangle<int> chainColumnArea_;
    bool sideCollapsed_ = false;                            ///< preferencia del usuario: la cadena plegada a mano
    bool channelCollapsed_ = false;                         ///< preferencia del usuario: el canal plegado a mano
    std::optional<SideFold> overrideLeft_, overrideRight_;  ///< toque con ESTE plugin; se olvida al cambiar de plugin
    bool autoBeforeLeft_ = false, autoBeforeRight_ = false; ///< la decisión anterior para este plugin fue automática
    bool reducedWhileExpanded_ = false; ///< sin `editorSize`: el motor publicó escala < 1 o recorte con todo desplegado
    SideFoldDecision fold_;
    void updateChainColumn();
    [[nodiscard]] juce::Rectangle<int> bodyBase() const;
    [[nodiscard]] SideFoldDecision computeFold(juce::Rectangle<int> body) const;
    void applyFoldState();
    /// Sin `editorSize`: la reducción viene del ALTO si la ventana publicada del editor deja ancho libre (el contenido
    /// escalado llena el alto y no el ancho). Entonces plegar no ayuda y no se pliega.
    [[nodiscard]] bool reductionDrivenByHeight() const;
};
} // namespace backlinedsp::ui
