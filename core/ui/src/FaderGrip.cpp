#include "backlinedsp/ui/FaderGrip.h"

#include "backlinedsp/ui/WheelLatch.h"
#include <tuple>

namespace backlinedsp::ui
{
FaderGrip::FaderGrip(juce::Component& host, Axis axis, std::function<float()> thumbCentre)
    : host_(host), axis_(axis), thumbCentre_(std::move(thumbCentre))
{
    WheelLatch::ensureInstalled(); // el registro global de la rueda (salvaguarda del desplazamiento)
}

FaderGrip::~FaderGrip() = default;

// ---- agarre ---------------------------------------------------------------------------------------------------------

bool FaderGrip::acceptsPointer(int sourceType, int sourceIndex) const noexcept
{
    return fader::pointerOwnsGesture(held_, ownerType_, ownerIndex_, sourceType, sourceIndex);
}

std::pair<int, int> FaderGrip::pointerIdOf(const juce::MouseEvent& e) const
{
    if (pointerIdOf_)
        return pointerIdOf_(e);
    return {static_cast<int>(e.source.getType()), e.source.getIndex()};
}

bool FaderGrip::ownerStillPressed() const
{
    if (isPointerPressed_)
        return isPointerPressed_(ownerType_, ownerIndex_);
    for (const auto& source : juce::Desktop::getInstance().getMouseSources())
        if (static_cast<int>(source.getType()) == ownerType_ && source.getIndex() == ownerIndex_)
            return source.isDragging();
    return false; // la fuente ya no existe
}

FaderGrip::Admit FaderGrip::admit(const juce::MouseEvent& e)
{
    const auto id = pointerIdOf(e);
    if (acceptsPointer(id.first, id.second))
        return Admit::Accepted;
    if (ownerStillPressed())
        return Admit::Rejected; // el dueño sigue pulsado: el otro puntero no toca el agarre
    // El dueño ya no está pulsado aunque su `mouseUp` no haya llegado (se perdió): se libera una sola vez y el evento
    // nuevo se atiende con normalidad. El control nunca queda bloqueado.
    held_ = false;
    return Admit::AcceptedAfterLostRelease;
}

bool FaderGrip::inZone(float pos, float thumbExtent, float ctl) const
{
    return fader::gripAt(pos, thumbCentre_(), thumbExtent, ctl).inZone;
}

fader::Grip FaderGrip::grab(const juce::MouseEvent& e, float thumbExtent, float ctl)
{
    const auto grip = fader::gripAt(positionOf(e), thumbCentre_(), thumbExtent, ctl);
    if (!grip.inZone)
        return grip;
    std::tie(ownerType_, ownerIndex_) = pointerIdOf(e);
    grabOffset_ = grip.offset;
    lastPointerGlobal_ = globalOf(e);
    lastOriginGlobal_ = host_.localPointToGlobal(juce::Point<float>());
    held_ = true;
    return grip;
}

void FaderGrip::reanchor()
{
    // `grabOffset_` (puntero − centro del mando) estaba medido con otra geometría: se vuelve a medir con el último
    // puntero en pantalla y el valor actual, de modo que el puntero quieto no mueva nada.
    grabOffset_ = axisOf(host_.getLocalPoint(nullptr, lastPointerGlobal_)) - thumbCentre_();
    lastOriginGlobal_ = host_.localPointToGlobal(juce::Point<float>());
}

void FaderGrip::geometryChanged()
{
    if (held_)
        reanchor();
}

FaderGrip::Drag FaderGrip::drag(const juce::MouseEvent& e)
{
    // Si el control (o un antecesor) se movió sin avisar desde el evento anterior, se re-ancla con el puntero anterior
    // y el valor actual: el movimiento del mundo no mueve el valor, sólo el del puntero.
    if (host_.localPointToGlobal(juce::Point<float>()) != lastOriginGlobal_)
        reanchor();
    Drag d;
    d.pointer = globalOf(e);
    d.moved = d.pointer != lastPointerGlobal_;
    lastPointerGlobal_ = d.pointer;
    d.target = positionOf(e) - grabOffset_;
    return d;
}

// ---- rueda ----------------------------------------------------------------------------------------------------------

void FaderGrip::mouseEnter()
{
    hoverSinceMs_ = WheelLatch::nowMs();
}

void FaderGrip::mouseExit()
{
    hoverSinceMs_ = -1;
    wheelAccumDb_ = 0.0f; // el gesto de rueda termina al salir el puntero: se descarta el resto
}

FaderGrip::WheelOutcome FaderGrip::wheel(const juce::MouseEvent& e, const juce::MouseWheelDetails& details,
                                         float notchDb, float fineDb, float smoothQuantumDb)
{
    if (details.deltaY == 0.0f)
        return {WheelKind::PassToParent, 0.0f}; // sólo horizontal: ni mueve ni se consume
    const auto now = WheelLatch::nowMs();
    if (hoverSinceMs_ < 0)
        hoverSinceMs_ = now; // sin `mouseEnter` (el padre se desplazó bajo un puntero quieto): cuenta desde este evento
    const auto last = WheelLatch::getInstance()->last();
    fader::WheelGate gate;
    gate.nowMs = now;
    gate.hoverSinceMs = hoverSinceMs_;
    gate.hasPrevious = last.has;
    gate.previousMs = last.ms;
    gate.previousWasOwn = ownWheelValid_ && last.seq == ownWheelSeq_;
    if (!fader::wheelGoesToControl(gate))
    {
        ownWheelValid_ = false;
        return {WheelKind::PassToParent, 0.0f}; // el padre sigue desplazándose
    }
    // El oyente global apuntará este evento justo después de atenderlo: ése será el número de orden que reconozca.
    ownWheelSeq_ = last.seq + 1;
    ownWheelValid_ = true;
    // El resto de una rueda suave (por debajo de un paso) pertenece a su gesto: si el gesto caducó, se descarta y no
    // adelanta ni altera el primer paso del siguiente. No exige que el control abra un gesto.
    if (hasOwnEvent_ && fader::wheelGestureEnded(now, lastOwnEventMs_))
        wheelAccumDb_ = 0.0f;
    hasOwnEvent_ = true;
    lastOwnEventMs_ = now;

    fader::WheelInput in;
    in.deltaY = details.deltaY;
    in.isSmooth = details.isSmooth;
    in.isInertial = details.isInertial;
    in.isReversed = details.isReversed;
    in.shift = e.mods.isShiftDown();
    const float step = fader::wheelStepDb(in, wheelAccumDb_, notchDb, fineDb, smoothQuantumDb);
    if (step == 0.0f)
        return {WheelKind::Consumed, 0.0f};
    lastWheelMs_ = now;
    return {WheelKind::Step, step};
}

void FaderGrip::openWheelGesture()
{
    if (wheelOpen_)
        return;
    wheelOpen_ = true;
    endTimer_.startTimer(50);
}

bool FaderGrip::closeWheelGesture()
{
    if (!wheelOpen_)
        return false;
    wheelOpen_ = false;
    wheelAccumDb_ = 0.0f;
    endTimer_.stopTimer();
    return true;
}

void FaderGrip::pollWheel()
{
    if (wheelOpen_ && fader::wheelGestureEnded(WheelLatch::nowMs(), lastWheelMs_))
    {
        closeWheelGesture();
        if (onWheelEnd)
            onWheelEnd();
    }
}
} // namespace backlinedsp::ui
