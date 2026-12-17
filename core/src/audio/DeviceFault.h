#pragma once

// WS-334 (3a): un fallo de dispositivo con su texto en español y, si el motor lo escribió, su causa con forma
// (`engine.cause.device.*`, `engine.cause.asio.*`). El texto es el que el motor publicó siempre; la causa (JSON de
// `{"code", "args"}`) deja que el cliente lo componga en su idioma. Un fallo que es texto de un driver o del sistema
// (el `openError` de JUCE) lleva `cause` vacía. No se usa en el hilo de audio (arma cadenas). No es API pública.

#include "backlinedsp/audio/AudioDevice.h"
#include "protocol/EngineTexts.h"

#include <string>
#include <utility>

namespace backlinedsp::audio_detail
{
struct DeviceFault
{
    std::string text;  ///< español; vacío = sin fallo
    std::string cause; ///< JSON de la causa, o vacío (sin forma)
    /// Fase 4: español del motor SIN forma en los catálogos (los avisos con este fallo salen sin `args` y el cliente
    /// enseña `text`). Distinto de `plain`, que es texto de un driver o del sistema y no se traduce. Tras la fase 4
    /// sólo lo llevan los textos que un test inyecta como si fueran del motor y la reserva de un número que no cabe.
    bool unformed = false;

    [[nodiscard]] bool empty() const noexcept
    {
        return text.empty();
    }

    /// El fallo de una causa de `engine_texts`: el texto sale de la misma tabla que el catálogo.
    [[nodiscard]] static DeviceFault of(const engine_texts::Cause& cause)
    {
        return {engine_texts::causeMessage(cause), engine_texts::causeToText(cause)};
    }

    /// El fallo como causa para un texto con forma: la suya si la tiene; si no, su texto (del driver o del sistema);
    /// `null` sin fallo.
    [[nodiscard]] engine_texts::Cause reason() const
    {
        if (!cause.empty())
        {
            auto parsed = engine_texts::causeFromText(cause);
            if (!parsed.is_null())
                return parsed;
        }
        return text.empty() ? engine_texts::Cause() : engine_texts::causeText(text);
    }

    /// Deja el fallo en la descripción de un dispositivo.
    void applyTo(AudioDeviceDescription& description) const
    {
        description.error = text;
        description.errorCause = cause;
    }

    /// Texto de un driver o del sistema: no se traduce y no lleva causa.
    [[nodiscard]] static DeviceFault plain(std::string text)
    {
        return {std::move(text), {}, false};
    }

    /// Español del motor sin forma (ver `unformed`).
    [[nodiscard]] static DeviceFault unformedText(std::string text)
    {
        return {std::move(text), {}, true};
    }

    /// Fase 4: dos motivos juntos, el del dispositivo nuevo y el de volver al anterior. El texto es el de siempre
    /// («{error}; tampoco se pudo volver al anterior: {restore}») y la causa es `device.restoreFailed` con las dos
    /// causas hijas (o el texto de cada una si es del driver). Si una de las dos es `unformed`, el todo lo es.
    [[nodiscard]] static DeviceFault combined(const DeviceFault& error, const DeviceFault& restore)
    {
        if (restore.empty())
            return error;
        if (error.unformed || restore.unformed)
            return unformedText(error.text + "; tampoco se pudo volver al anterior: " + restore.text);
        return of(engine_texts::causeDeviceRestoreFailed(error.reason(), restore.reason()));
    }
};

/// Fase 4: un aviso de dispositivo (`warnings`) con su causa en paralelo (`warningCauses`, siempre del mismo tamaño).
/// Vale para `AudioDeviceDescription` y `ResolvedDevices`.
template <typename T> void addWarning(T& target, const engine_texts::Cause& cause)
{
    target.warnings.push_back(engine_texts::causeMessage(cause));
    target.warningCauses.push_back(engine_texts::causeToText(cause));
}
} // namespace backlinedsp::audio_detail
