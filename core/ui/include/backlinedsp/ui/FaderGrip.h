#pragma once

// WS-277 (b): el mecanismo común de agarre y rueda de los deslizadores de nivel (`BigFader`, `LevelSlider`,
// `ListenLevelBar`), extraído de lo ya probado en `BigFader` (seis rondas de QA de la parte a) para no copiarlo.
//
// Agarre:
//   - Sólo el mando agarra (zona invisible de al menos `ctl` a lo largo del recorrido) y se arrastra sin salto.
//   - Un clic o toque en el carril no hace nada.
//   - El agarre se ancla al puntero en pantalla: un cambio de posición o de tamaño del control, o el desplazamiento de
//     un antecesor, a mitad de arrastre no mueve el valor. Un puntero quieto no emite nada.
//   - El agarre pertenece al puntero que lo abrió (tipo e índice de la fuente; el ratón y el primer dedo comparten el
//     índice 0). Los eventos de otro puntero se ignoran mientras el dueño siga pulsado.
//   - Si el dueño ya no está pulsado (se perdió su `mouseUp`), el agarre se libera: el control nunca queda bloqueado.
//
// Rueda:
//   - Sólo el eje vertical; rueda arriba = más nivel, también en los deslizadores horizontales.
//   - Salvaguarda de no robar un desplazamiento del padre (`WheelLatch`, `rack/FaderGestureLogic.h`).
//   - El resto de una rueda suave se descarta cuando el gesto de rueda caduca o sale el puntero.
//
// SUPUESTO: ningún antecesor aplica una transformación de escala durante un arrastre (hoy no existe en la
// jerarquía). Si algún día la hay, la distancia de agarre (píxeles locales) dejaría de equivaler a la de pantalla.
// La lógica pura (zona, paso de la rueda, salvaguarda, dueño) vive en `rack/FaderGestureLogic.h`. @thread main

#include "backlinedsp/ui/rack/FaderGestureLogic.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <utility>

namespace backlinedsp::ui
{
struct FaderTestAccess;

class FaderGrip
{
public:
    enum class Axis
    {
        Horizontal,
        Vertical
    };
    /// `thumbCentre`: centro del mando, en coordenadas locales del control y a lo largo de `axis`, con el valor actual.
    FaderGrip(juce::Component& host, Axis axis, std::function<float()> thumbCentre);
    ~FaderGrip();
    FaderGrip(const FaderGrip&) = delete;
    FaderGrip& operator=(const FaderGrip&) = delete;

    // ---- agarre -------------------------------------------------------------------------------------------------
    enum class Admit
    {
        Rejected,                ///< otro puntero con el agarre ajeno aún pulsado: se ignora
        Accepted,                ///< sin agarre, o evento del dueño
        AcceptedAfterLostRelease ///< el dueño ya no estaba pulsado: se liberó; el llamador cierra su gesto y atiende el
                                 ///< evento
    };
    [[nodiscard]] Admit admit(const juce::MouseEvent& e);
    [[nodiscard]] bool acceptsPointer(int sourceType, int sourceIndex) const noexcept;
    [[nodiscard]] bool held() const noexcept
    {
        return held_;
    }
    /// Intenta agarrar el mando con un `mouseDown`: dentro de la zona (el mando ampliado a `ctl`) toma el agarre, anota
    /// el dueño, el desplazamiento y el puntero en pantalla, y devuelve `inZone`; fuera no hace nada.
    [[nodiscard]] fader::Grip grab(const juce::MouseEvent& e, float thumbExtent, float ctl);
    [[nodiscard]] bool inZone(float pos, float thumbExtent, float ctl) const;
    [[nodiscard]] float positionOf(const juce::MouseEvent& e) const noexcept
    {
        return axis_ == Axis::Vertical ? e.position.y : e.position.x;
    }
    [[nodiscard]] juce::Point<float> globalOf(const juce::MouseEvent& e) const
    {
        return host_.localPointToGlobal(e.position);
    }
    struct Drag
    {
        bool moved = false;         ///< el puntero se movió en pantalla desde el evento anterior
        float target = 0.0f;        ///< posición local del mando que corresponde al puntero (puntero − desplazamiento)
        juce::Point<float> pointer; ///< puntero en pantalla
    };
    /// Un `mouseDrag` del dueño: re-ancla si el control se movió sin avisar (antecesor desplazado) y dice si el puntero
    /// se movió y qué posición local del mando le corresponde.
    [[nodiscard]] Drag drag(const juce::MouseEvent& e);
    void release() noexcept
    {
        held_ = false;
    }
    /// `moved()` / `resized()` del control: con un agarre abierto, lo vuelve a anclar al valor actual.
    void geometryChanged();

    // ---- rueda --------------------------------------------------------------------------------------------------
    void mouseEnter();
    void mouseExit();
    enum class WheelKind
    {
        PassToParent, ///< no es del control (horizontal, sin la salvaguarda): el llamador llama a
                      ///< `Component::mouseWheelMove`
        Consumed,     ///< del control pero sin paso (inercia, rueda suave sin una décima): no se reenvía
        Step          ///< mover `stepDb`
    };
    struct WheelOutcome
    {
        WheelKind kind = WheelKind::PassToParent;
        float stepDb = 0.0f;
    };
    [[nodiscard]] WheelOutcome wheel(const juce::MouseEvent& e, const juce::MouseWheelDetails& details, float notchDb,
                                     float fineDb, float smoothQuantumDb = 0.1f);
    [[nodiscard]] bool wheelOpen() const noexcept
    {
        return wheelOpen_;
    }
    /// Abre el gesto de rueda (arranca el temporizador de cierre).
    void openWheelGesture();
    /// Lo cierra si estaba abierto (devuelve si lo estaba); no llama a `onWheelEnd`.
    bool closeWheelGesture();
    /// Cierra el gesto si pasó `kWheelGestureEndMs` sin rueda y llama a `onWheelEnd`. Lo llama el temporizador interno.
    void pollWheel();
    std::function<void()> onWheelEnd;

private:
    friend struct FaderTestAccess;
    struct EndTimer final : juce::Timer
    {
        explicit EndTimer(FaderGrip& o) : owner(o)
        {
        }
        void timerCallback() override
        {
            owner.pollWheel();
        }
        FaderGrip& owner;
    };
    [[nodiscard]] std::pair<int, int> pointerIdOf(const juce::MouseEvent& e) const;
    [[nodiscard]] bool ownerStillPressed() const;
    void reanchor();
    [[nodiscard]] float axisOf(const juce::Point<float>& p) const noexcept
    {
        return axis_ == Axis::Vertical ? p.y : p.x;
    }

    juce::Component& host_;
    Axis axis_;
    std::function<float()> thumbCentre_;
    // Costuras de prueba (sólo `FaderTestAccess`; JUCE no deja fabricar un segundo `MouseInputSource`).
    std::function<std::pair<int, int>(const juce::MouseEvent&)> pointerIdOf_;
    std::function<bool(int, int)> isPointerPressed_;

    bool held_ = false;
    int ownerType_ = 0;
    int ownerIndex_ = 0;
    float grabOffset_ = 0.0f;
    juce::Point<float> lastPointerGlobal_;
    juce::Point<float> lastOriginGlobal_;

    std::int64_t hoverSinceMs_ = -1;
    std::int64_t lastWheelMs_ = 0;
    std::int64_t lastOwnEventMs_ = 0; ///< último evento de rueda atendido, con paso o sin él
    bool hasOwnEvent_ = false;
    std::uint64_t ownWheelSeq_ = 0;
    bool ownWheelValid_ = false;
    bool wheelOpen_ = false;
    float wheelAccumDb_ = 0.0f;
    EndTimer endTimer_{*this};
};
} // namespace backlinedsp::ui
