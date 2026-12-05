#pragma once

// WS-264 (b): confirmación del pánico urgente de una tanda de control (EngineImpl::pumpControl) también cuando la tanda
// lanza. El invariante de UrgentPanic es «contado ⇒ aplicado»: main sólo confirma una petición después de haber
// aplicado el pánico activo que pidió. Antes, una excepción entre el sondeo y la confirmación dejaba las peticiones sin
// confirmar y el audio forzado al pánico para siempre (ni `panic.set {on: false}` lo quitaba). No es API pública.

#include "backlinedsp/audio/UrgentPanic.h"

#include <cstdint>
#include <utility>

namespace backlinedsp::engine_detail
{
/// Las `count` peticiones de pánico urgente que trajo una tanda. Camino normal: la tanda aplica el pánico y llama a
/// confirm(). Si sale del ámbito sin confirmar (una excepción), aplica el pánico activo con `applyPanic` y sólo
/// entonces confirma; si `applyPanic` también lanza, no confirma: el audio sigue forzado al pánico (el lado seguro)
/// hasta que una vuelta de main lo aplique. Ante la duda se queda en pánico, también si la tanda ya lo había apagado
/// después. No reserva memoria. @thread main @owner presta `urgent` @blocking no
template <typename ApplyPanic> class UrgentPanicConfirmation
{
public:
    UrgentPanicConfirmation(UrgentPanic& urgent, std::uint64_t count, ApplyPanic applyPanic)
        : urgent_(urgent), count_(count), applyPanic_(std::move(applyPanic))
    {
    }

    ~UrgentPanicConfirmation()
    {
        if (count_ == 0)
            return;
        try
        {
            applyPanic_();
            urgent_.acknowledge(count_);
        }
        catch (...)
        {
        }
    }

    UrgentPanicConfirmation(const UrgentPanicConfirmation&) = delete;
    UrgentPanicConfirmation& operator=(const UrgentPanicConfirmation&) = delete;

    /// La tanda ya aplicó y publicó el pánico pedido: confirma las peticiones. @thread main @blocking rt
    void confirm() noexcept
    {
        if (count_ != 0)
            urgent_.acknowledge(count_);
        count_ = 0;
    }

private:
    UrgentPanic& urgent_;
    std::uint64_t count_ = 0;
    ApplyPanic applyPanic_;
};
} // namespace backlinedsp::engine_detail
