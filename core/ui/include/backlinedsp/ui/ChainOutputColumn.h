#pragma once

// WS-163 (b): la columna fija «Salida y envíos» a la derecha del lienzo de la Cadena (ADR-0013 decisión 1). De arriba
// abajo: «Va a» (por qué salida sale el canal), «Hasta la PA», el fader del canal con su valor tecleable, una fila de
// envío por cada bus (nombre, Post/Pre, fader con valor tecleable, M, «→» y quitar) y las keys que manda el canal. La
// lista de filas se desplaza; «Va a» y el fader quedan fijos. El componente sólo pinta y avisa por callbacks: no conoce
// el motor (habla `ChainView`, por `IRackSource`). Todo es táctil: objetivos de al menos `ctl` (44 / 56 px) y ninguna
// función depende de hover ni de clic derecho.
//
// WS-163 (c): al final de las filas, «+ Bus de efecto» (la biblioteca en modo elegir: tocar un plugin crea bus, plugin
// y envío en una orden y la fila nueva nace a −∞). Y `ChainReceivesPanel`, el panel «Recibe de» de la Cadena de un bus,
// que reparte las MISMAS filas (`RowView`, el mismo cableado `bindRow`) por canal que manda al bus.

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/FaderGrip.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/ChainLogic.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
/// Fader horizontal en dB, de −∞ (−60) a +6, con la ley lineal en dB de todos los faders. WS-277 (b): SÓLO EL MANDO
/// agarra (su zona, invisible, mide al menos `ctl` a lo largo del recorrido) y se arrastra sin salto; un clic o toque
/// en el carril no cambia el valor ni manda nada (un toque involuntario en directo no mueve el nivel). Una fila sin
/// envío se crea arrastrando el mando desde −∞ y soltando; un toque no crea nada. Rueda del ratón: sólo el eje
/// vertical, rueda arriba = más nivel, 1 dB por muesca (0,1 con Mayús; panel táctil, 12 dB por unidad), con la
/// salvaguarda de no robar el desplazamiento de la Cadena (`FaderGrip`, `WheelLatch`). Flechas izquierda y derecha (1
/// dB, Mayús 0,1 dB). No hay «doble toque a 0 dB»: una fila sin envío nunca pasa por 0 dB al crearse. `onChange` se
/// llama durante el gesto y `onRelease` al soltar un arrastre que cambió el valor. Bloqueado (`setBlocked`), no cambia:
/// un toque sólo avisa por `onBlockedTap`. El agarre pertenece al puntero que lo abrió y se ancla al puntero en
/// pantalla (ver `FaderGrip.h`).
class LevelSlider : public DesignComponent
{
public:
    LevelSlider();

    /// Pone el valor sin avisar. Mientras se arrastra no se mueve (la fuente aún no ha devuelto el valor del gesto).
    void setValueDb(float db);
    [[nodiscard]] float valueDb() const noexcept
    {
        return valueDb_;
    }
    [[nodiscard]] bool dragging() const noexcept
    {
        return dragging_;
    }
    void setBlocked(bool blocked);
    /// WS-211 (c): rango en dB (por defecto el de los faders, −60…+6). La ganancia de entrada lo pone de −24 a +12. El
    /// valor vigente se satura al nuevo rango.
    void setRange(float minDb, float maxDb);
    [[nodiscard]] float minDb() const noexcept
    {
        return minDb_;
    }
    [[nodiscard]] float maxDb() const noexcept
    {
        return maxDb_;
    }
    /// Sin teclado (flechas) el fader sólo responde al dedo: una fila sin envío no debe crear uno a −59 dB con una
    /// flecha.
    void setKeyboardEnabled(bool enabled);
    [[nodiscard]] bool blocked() const noexcept
    {
        return blocked_;
    }
    /// Valor para una posición x (coordenadas del componente) y posición del centro del tirador para un valor.
    [[nodiscard]] float dbForX(float x) const;
    [[nodiscard]] float xForDb(float db) const;
    [[nodiscard]] juce::Rectangle<float> trackBounds() const;
    [[nodiscard]] int thumbWidth() const;

    [[nodiscard]] bool isInteractive() const override
    {
        return true;
    }

    std::function<void(float)> onChange;
    std::function<void(float)> onRelease;
    std::function<void()> onBlockedTap;

    /// Los tres tiempos de un gesto, en la coordenada x del componente: los usan los eventos del ratón y el dedo
    /// (`mouseDown`, `mouseDrag`, `mouseUp`) y las pruebas, con un evento sintético del puntero principal (sin ningún
    /// evento del sistema). WS-277 (b): `pressAt` sólo agarra si `x` cae en la zona del mando.
    void pressAt(float x);
    void dragAt(float x);
    void releaseAt(float x);
    /// ¿Puede el puntero (tipo, índice) tocar el agarre abierto? Sin agarre, cualquiera; con él, sólo su dueño.
    [[nodiscard]] bool acceptsPointer(int sourceType, int sourceIndex) const noexcept
    {
        return grip_.acceptsPointer(sourceType, sourceIndex);
    }

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void moved() override;
    void resized() override;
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
    /// Ocultarlo, desactivarlo o sacarlo del padre con un arrastre abierto lo cierra como un «soltar».
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void enablementChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    friend struct FaderTestAccess;
    void handleDown(const juce::MouseEvent& e);
    void handleDrag(const juce::MouseEvent& e);
    void handleUp(const juce::MouseEvent& e);
    [[nodiscard]] bool admits(const juce::MouseEvent& e);
    void finishDrag();
    void cancelDrag();
    [[nodiscard]] juce::MouseEvent syntheticEvent(float x) const;
    void apply(float db, bool release);
    [[nodiscard]] float clampToRange(float db) const noexcept;
    [[nodiscard]] float fractionOf(float db) const noexcept;

    float minDb_ = kMinDb;
    float maxDb_ = kMaxDb;
    float valueDb_ = kMinDb;
    bool dragging_ = false;
    bool blocked_ = false;
    bool keyboardEnabled_ = true;
    float dragStartDb_ = kMinDb;
    FaderGrip grip_{*this, FaderGrip::Axis::Horizontal, [this] { return xForDb(valueDb_); }};
};

/// Lo que pinta la columna; lo arma `ChainView` desde el `RackState` y el `ChainState` del canal.
struct OutputColumnData
{
    bool valid = false;      ///< hay un canal que mostrar (si no, la columna se oculta)
    bool showMode = false;   ///< SHOW: «Va a», Post/Pre, quitar y las filas sin envío atenuados
    juce::String route;      ///< «Va a: Sal 1-2»
    juce::String routeValue; ///< WS-301: lo mismo sin el rótulo («Sal 1-2»); lo pinta el nodo SALIDA
    juce::String pa;         ///< «Hasta la PA 2,7 ms (motor)»
    juce::String
        paDetail; ///< WS-166 (a): con grupos, el desglose «Voz 5,5 ms + Batería 1,3 ms = 6,8 ms»; vacío sin ellos
    float faderDb = 0.0f; ///< el fader del canal (el mismo valor que el del Rack)
    /// WS-214: con las claves del motor (`stageGainsKnown`) hay una fila «Ganancia de entrada» (deslizador de −24 a +12
    /// dB y valor) encima del fader. WS-215: la ganancia de salida de la cadena ya no existe (ni su aviso).
    bool gainKnown = false;
    float inputGainDb = 0.0f;
    std::vector<SendRow> rows;
    std::vector<KeyRow> keys;
};

/// Las acciones de una fila de envío (nivel, valor, M, Post/Pre, abrir, quitar). Las comparten la columna (la clave de
/// fila es el bus) y el panel «Recibe de» (la clave es el canal que manda).
struct SendRowCallbacks
{
    std::function<void(ChannelId, float, bool)> onSendLevel; ///< (clave, nivel, soltado) de la fila
    std::function<void(ChannelId)> onSendValue;              ///< toque en el valor de la fila: teclearlo
    std::function<void(ChannelId)> onSendMute;
    std::function<void(ChannelId)> onSendPre;
    std::function<void(ChannelId)> onSendOpen; ///< «→»: abre la Cadena del otro extremo
    std::function<void(ChannelId)> onSendRemove;
    std::function<void(ChannelId)> onSendBlocked; ///< toque en el fader de una fila bloqueada
    std::function<void(ChannelId)> onSendTap;     ///< WS-166 (b): «⋯» de la fila: abre el menú «Toma» del envío
};

class ChainOutputColumn : public WsComponent, public SendRowCallbacks
{
public:
    /// Una fila de envío. Los miembros son públicos para las pruebas y las capturas; sólo la columna los modifica.
    class RowView : public juce::Component
    {
    public:
        RowView();
        /// De qué lado se lee la fila: en la columna, el bus al que va el envío; en «Recibe de» (WS-163 c), el canal
        /// que lo manda (nombre, ayuda de «→» y nombres accesibles cambian; la fila es la misma).
        enum class Side
        {
            ToBus,
            FromChannel
        };
        void setSide(Side side);
        [[nodiscard]] Side side() const noexcept
        {
            return side_;
        }
        /// La clave con la que la fila avisa y se busca: el bus (columna) o el canal que manda (Recibe de).
        [[nodiscard]] ChannelId key() const noexcept
        {
            return side_ == Side::FromChannel ? row_.from : row_.bus;
        }
        void update(const SendRow& row, bool showMode, bool force = false);
        [[nodiscard]] const SendRow& data() const noexcept
        {
            return row_;
        }
        /// Con un envío recién soltado que aún no ha llegado del motor, la fila enseña el nivel soltado.
        void setPendingDb(float db);
        void clearPending();
        void refreshView(); ///< vuelve a pintar la fila con lo que sabe (el fader suelto vuelve a su valor)
        /// Pasado `kPendingMs` sin que el motor confirme el envío, la fila vuelve a −∞. true si lo hizo.
        bool expirePending();
        [[nodiscard]] bool pending() const noexcept
        {
            return pending_;
        }
        /// Lo que espera la fila a que el motor confirme el envío que acaba de pedir antes de volver a −∞.
        static constexpr juce::uint32 kPendingMs = 2000;
        void setStyle(const Theme& theme, ThemeMode mode, Density density, TextScale scale);
        void paint(juce::Graphics&) override;
        void resized() override;
        [[nodiscard]] static int heightFor(Density density);

        IconButton pre, mute, open, remove, value;
        IconButton more; ///< WS-166 (b): «⋯» (menú «Toma»); sólo en una fila con envío
        LevelSlider fader;
        /// WS-166 (b): la línea «Toma: Después de «EQ voz»» bajo el nombre (vacía si la fila no tiene envío).
        [[nodiscard]] juce::Rectangle<int> tapBounds() const noexcept
        {
            return tapArea_;
        }

    private:
        void refreshTexts();

        Theme theme_;
        Density density_ = Density::Normal;
        SendRow row_;
        Side side_ = Side::ToBus;
        bool showMode_ = false;
        bool pending_ = false;
        float pendingDb_ = kMinDb;
        juce::uint32 pendingSince_ = 0; ///< ms del reloj de JUCE en que se soltó; pasados `kPendingMs` la fila se rinde
        juce::Rectangle<int> nameArea_, tapArea_;
    };

    /// Una key que manda el canal, con su «Quitar».
    class KeyRowView : public juce::Component
    {
    public:
        KeyRowView();
        void update(const KeyRow& row, bool showMode);
        [[nodiscard]] const KeyRow& data() const noexcept
        {
            return row_;
        }
        void setStyle(const Theme& theme, ThemeMode mode, Density density, TextScale scale);
        void paint(juce::Graphics&) override;
        void resized() override;
        [[nodiscard]] static int heightFor(Density density);

        IconButton remove;

    private:
        Theme theme_;
        Density density_ = Density::Normal;
        KeyRow row_;
        juce::Rectangle<int> textArea_;
    };

    ChainOutputColumn();
    ~ChainOutputColumn() override;

    /// Relee los datos. Sólo reconstruye las filas si cambian los buses o las keys; si no, actualiza lo que cambió y no
    /// repinta el resto (un cambio de nivel de un envío repinta esa fila).
    void setData(const OutputColumnData& data);
    [[nodiscard]] const OutputColumnData& data() const noexcept
    {
        return data_;
    }

    // --- Callbacks: los pone `ChainView` ---
    std::function<void()> onRoute;            ///< toque en «Va a»
    std::function<void(float)> onFaderChange; ///< el fader del canal se mueve
    std::function<void()> onFaderValue;       ///< toque en el valor del fader: teclearlo
    std::function<void(float)> onGainChange;  ///< WS-214: la ganancia de entrada se mueve (dB)
    std::function<void()> onGainValue;        ///< WS-214: toque en su valor: teclearlo
    std::function<void(NodeId)> onKeyRemove;
    std::function<void()> onAddEffectBus; ///< WS-163 (c): «+ Bus de efecto»

    /// Cablea una fila con las acciones de `callbacks` bajo la clave `key` (la columna y «Recibe de» la comparten).
    static void bindRow(RowView& row, ChannelId key, SendRowCallbacks& callbacks);

    // --- Para las pruebas y las capturas ---
    [[nodiscard]] ModulePatchCell& routeCell() noexcept
    {
        return route_;
    }
    [[nodiscard]] LevelSlider& faderSlider() noexcept
    {
        return fader_;
    }
    [[nodiscard]] IconButton& faderValueButton() noexcept
    {
        return faderValue_;
    }
    /// WS-214: la fila «Ganancia de entrada» (mismo componente que la fila «Fader») y su valor.
    [[nodiscard]] LevelSlider& gainSlider() noexcept
    {
        return gain_;
    }
    [[nodiscard]] IconButton& gainValueButton() noexcept
    {
        return gainValue_;
    }
    [[nodiscard]] bool gainRowShown() const noexcept
    {
        return gain_.isVisible();
    }
    [[nodiscard]] juce::Rectangle<int> gainRowBounds() const noexcept
    {
        return gain_.getBounds().getUnion(gainValue_.getBounds());
    }
    /// WS-214: lleva el foco del teclado al deslizador de la ganancia de entrada (lo pide la línea del nodo ENTRADA).
    void focusInputGain();
    /// Cuántas veces se pidió ese foco (las pruebas: sin ventana el teclado no tiene foco real).
    [[nodiscard]] int gainFocusRequests() const noexcept
    {
        return gainFocusRequests_;
    }
    /// WS-163 (c): «+ Bus de efecto», al final de las filas de envío (dentro de la lista que se desplaza).
    [[nodiscard]] IconButton& addEffectBusButton() noexcept
    {
        return addEffectBus_;
    }
    /// Desplaza la lista hasta el final (para que se vea la fila de un bus recién creado).
    void scrollToEnd();
    /// Una fila sin envío que se soltó y no llegó a crearse (error del motor, −∞ o bloqueada) vuelve a −∞.
    void clearPending(ChannelId bus);
    /// La creación de un envío ya salió hacia el motor y aún no hay confirmación: la fila enseña `db` y no admite otra.
    void markPending(ChannelId bus, float db);
    [[nodiscard]] bool isPending(ChannelId bus);
    /// Limpia las filas cuya creación no se confirmó a tiempo (lo llama el temporizador de la Cadena). Cuántas limpió.
    int expirePending();
    [[nodiscard]] RowView* rowFor(ChannelId bus);
    [[nodiscard]] KeyRowView* keyFor(NodeId send);
    [[nodiscard]] int rowCount() const noexcept
    {
        return static_cast<int>(rows_.size());
    }
    [[nodiscard]] int keyCount() const noexcept
    {
        return static_cast<int>(keys_.size());
    }
    [[nodiscard]] juce::Viewport& viewport() noexcept
    {
        return viewport_;
    }
    [[nodiscard]] juce::Rectangle<int> paBounds() const noexcept
    {
        return paArea_;
    }
    /// WS-166 (a): la segunda línea de «Hasta la PA» (el desglose con grupos); vacía sin ellos.
    [[nodiscard]] juce::Rectangle<int> paDetailBounds() const noexcept
    {
        return paDetailArea_;
    }
    [[nodiscard]] juce::Rectangle<int> headerBounds() const noexcept
    {
        return headerArea_;
    }
    /// Alto que pide el contenido de la lista (filas y keys) con el ancho actual.
    [[nodiscard]] int listContentHeight() const noexcept
    {
        return content_.getHeight();
    }
    /// Cuántas veces `setData` reconstruyó las filas (y no sólo las actualizó): las pruebas comprueban que un cambio de
    /// nivel no las reconstruye.
    [[nodiscard]] int rebuilds() const noexcept
    {
        return rebuilds_;
    }

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    class Content : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override;
        juce::Rectangle<int> keysCaption;
        const ChainOutputColumn* owner = nullptr;
    };

    void rebuild();
    void layoutContent();
    void applyChildStyle();

    OutputColumnData data_;
    ModulePatchCell route_;
    LevelSlider fader_;
    IconButton faderValue_;
    LevelSlider gain_;     ///< WS-214: ganancia de entrada de la cadena
    IconButton gainValue_; ///< WS-214
    int gainFocusRequests_ = 0;
    juce::Rectangle<int> gainCaptionArea_;
    IconButton addEffectBus_; ///< WS-163 (c)
    juce::Viewport viewport_;
    Content content_;
    std::vector<std::unique_ptr<RowView>> rows_;
    std::vector<std::unique_ptr<KeyRowView>> keys_;
    juce::Rectangle<int> headerArea_, paArea_, paDetailArea_, faderLabelArea_, sendsCaption_;
    int rebuilds_ = 0;
};
/// Lo que pinta el panel «Recibe de»; lo arma `ChainView` con `busReceives` y `busReceiveRows`.
struct ReceivesData
{
    bool valid = false;
    bool showMode = false;
    juce::String title;   ///< «RECIBE DE · 3 canales»
    juce::String busName; ///< «5 Reverb»
    juce::String
        members; ///< WS-166 (a): en un grupo, «Salen por aquí: 3 Bombo −3,0 dB · 4 Caja 0,0 dB»; vacío si no hay
    std::vector<SendRow> rows;
};

/// WS-163 (c): el panel «Recibe de» de la Cadena de un bus: una fila por canal que puede mandarle (fader, valor
/// tecleable, M, Post/Pre, «→» y quitar), las mismas que las de la columna. Una fila sin envío está a −∞ y se crea al
/// soltar su fader. Capa propia dentro de la vista (no una ventana): tocar fuera, «Cerrar» o Esc la cierran.
class ChainReceivesPanel : public WsComponent, public SendRowCallbacks
{
public:
    ChainReceivesPanel();
    ~ChainReceivesPanel() override;

    /// Relee las filas (sólo reconstruye si cambian los canales; un cambio de nivel actualiza esa fila).
    void setData(const ReceivesData& data);
    [[nodiscard]] const ReceivesData& data() const noexcept
    {
        return data_;
    }
    void open(const ReceivesData& data);
    void close();
    [[nodiscard]] bool isOpen() const noexcept
    {
        return isVisible();
    }
    std::function<void()> onClose;

    [[nodiscard]] ChainOutputColumn::RowView* rowFor(ChannelId from);
    void markPending(ChannelId from, float db);
    [[nodiscard]] bool isPending(ChannelId from);
    void clearPending(ChannelId from);
    int expirePending();
    [[nodiscard]] int rowCount() const noexcept
    {
        return static_cast<int>(rows_.size());
    }
    [[nodiscard]] WsButton& closeButton() noexcept
    {
        return close_;
    }
    [[nodiscard]] juce::Viewport& viewport() noexcept
    {
        return viewport_;
    }
    [[nodiscard]] juce::Rectangle<int> boxBounds() const noexcept
    {
        return box_;
    }
    [[nodiscard]] int rebuilds() const noexcept
    {
        return rebuilds_;
    }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;

protected:
    void styleChanged() override;

private:
    class Content : public juce::Component
    {
    public:
        void paint(juce::Graphics&) override
        {
        }
    };
    void rebuild();
    void layoutContent();
    void applyChildStyle();

    ReceivesData data_;
    WsButton close_{tr("app.chain.close")};
    juce::Viewport viewport_;
    Content content_;
    std::vector<std::unique_ptr<ChainOutputColumn::RowView>> rows_;
    juce::Rectangle<int> box_, titleArea_, membersArea_;
    int rebuilds_ = 0;
};
} // namespace backlinedsp::ui
