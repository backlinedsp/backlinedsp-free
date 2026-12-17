#pragma once

// OSC mínimo del control externo (WS-018): entrada UDP y salida opcional. Sin JUCE en esta cabecera (juce_osc vive
// en Osc.cpp). El hilo de red de OSC sólo interpreta la dirección y encola; el hilo principal drena en pump().
//
// Direcciones de entrada:
//   /ws/snapshot/recall i          i = parte numérica del id del snapshot (sn3 -> 3)
//   /ws/snapshot/step i            i = +1 / -1
//   /ws/param/<nodeId>/<paramId> f nodeId como en el protocolo ("pl2"), paramId decimal, f normalizado 0..1
// Salida: /ws/snapshot/active i s  (id numérico y nombre) cuando cambia el snapshot activo.

#include "backlinedsp/Ids.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Mensaje OSC de entrada ya interpretado; trivialmente copiable. @thread any @owner valor @blocking rt
struct OscMessage
{
    enum class Kind : std::uint8_t
    {
        SnapshotRecall,
        SnapshotStep,
        ParamSet
    };
    Kind kind = Kind::SnapshotRecall;
    std::int32_t integer = 0; ///< SnapshotRecall: número de snapshot; SnapshotStep: paso
    PluginId plugin;          ///< ParamSet
    ParamId param;            ///< ParamSet
    float value = 0.0f;       ///< ParamSet: normalizado (ya recortado a 0..1)
};

/// WS-334 (2a3): por qué falló el último `OscEndpoint::open()`, sin texto: el motor lo compone en
/// `engine.error.control.oscPortBusy.<forma>` y el texto en español que devuelve `open()` queda para el registro.
struct OscOpenFailure
{
    enum class Kind : std::uint8_t
    {
        None,          ///< abrió bien (o no se ha intentado)
        InPortBusy,    ///< no se pudo enlazar el puerto de entrada (`inPort`)
        ReceiveFailed, ///< enlazó `inPort` pero no arrancó la recepción
        OutputFailed   ///< no se pudo abrir la salida `outHost:outPort`; la entrada `inPort` se cerró
    };
    Kind kind = Kind::None;
    std::uint16_t inPort = 0; ///< el pedido (`InPortBusy`) o el enlazado (`ReceiveFailed`, `OutputFailed`)
    std::string outHost;
    std::uint16_t outPort = 0;
};

/// Extremo OSC. @thread open/close/drain/send*: main; la recepción corre en un hilo de red propio de la implementación
/// @owner el motor @blocking open/close: sí; sendActiveSnapshot: no (UDP sin espera)
class OscEndpoint
{
public:
    OscEndpoint();
    ~OscEndpoint();
    OscEndpoint(const OscEndpoint&) = delete;
    OscEndpoint& operator=(const OscEndpoint&) = delete;

    /// Abre la entrada UDP en `inPort` (0 = puerto efímero y sólo loopback, para tests; ver inPort()) y, si `outHost`
    /// no está vacío, la salida a `outHost:outPort`. Devuelve un error legible o vacío. @thread main
    std::string open(std::uint16_t inPort, const std::string& outHost, std::uint16_t outPort);
    /// El fallo del último `open()` con forma (`Kind::None` si abrió). @thread main
    [[nodiscard]] const OscOpenFailure& lastFailure() const noexcept;
    void close();
    [[nodiscard]] bool isOpen() const noexcept;

    /// Puerto UDP de entrada realmente enlazado (0 si cerrado). @thread main
    [[nodiscard]] std::uint16_t inPort() const noexcept;

    /// Entrega lo pendiente (como mucho `maxMessages`). @thread main
    std::size_t drain(const std::function<void(const OscMessage&)>& handler, std::size_t maxMessages = 1024);

    /// Envía `/ws/snapshot/active i s`; no hace nada sin salida configurada. @thread main
    void sendActiveSnapshot(SnapshotId id, std::string_view name);

    /// Mensajes de entrada descartados (cola llena). @thread any
    [[nodiscard]] std::uint64_t dropped() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace backlinedsp
