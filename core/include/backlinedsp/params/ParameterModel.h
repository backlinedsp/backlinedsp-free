#pragma once

// Modelo de parámetros de una instancia de plugin (WS-012; WS-014 para CLAP). Cara "main" del modelo: metadatos, valor
// actual, cambios desde clientes/MIDI/sesión, gestos y texto. La cara "audio" es PluginInstance::process().

#include "backlinedsp/params/ParamTypes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace backlinedsp
{
/// Parámetros de una instancia. Flujo de valores:
///  - host -> plugin: setValue() actualiza la caché y entrega el valor para el siguiente bloque. En VST3/AU (JUCE) se
///    aplica en main, donde el host de JUCE actualiza además el editor en el acto (SPIKE-ipc, recomendación 5); en
///    CLAP se encola un ParamEvent (SPSC main -> audio) que la instancia aplica al principio de process(). El recall
///    de snapshots NO pasa por aquí: va en un RecallPlan aplicado en un único bloque (AudioGraph::submitRecall()).
///  - plugin -> host: lo que el plugin cambia (editor propio, eventos de salida de CLAP en el audio) actualiza la caché
///    y marca el parámetro como sucio sin asignar ni bloquear; main lo recoge con takeUpdates().
/// @thread ver métodos @owner la PluginInstance que lo expone (misma vida) @blocking ver métodos
class ParameterModel
{
public:
    virtual ~ParameterModel() = default;

    /// Número de parámetros publicados. @thread main @owner sin transferencia @blocking no
    virtual std::size_t size() const = 0;

    /// Metadatos del parámetro `index` (< size()).
    /// @thread main @owner referencia prestada, válida hasta que cambie layoutRevision() @blocking no
    virtual const ParamInfo& info(ParamIndex index) const = 0;

    /// Índice del id estable; nullopt si el plugin ya no lo publica (sesión guardada con otra versión).
    /// @thread main @owner valor @blocking no
    virtual std::optional<ParamIndex> find(ParamId id) const = 0;

    /// Valor normalizado actual 0..1, leído de la caché atómica. @thread any @owner valor @blocking rt
    virtual float value(ParamIndex index) const noexcept = 0;

    /// Pide un valor (recortado a 0..1 y cuantizado si es discreto). Llega al plugin al inicio del siguiente bloque:
    /// medido en WS-007, 0,3 ms desde la UI hasta aquí y 5,3 ms de media hasta el bloque a 480 muestras.
    /// @thread main @owner sin transferencia @blocking no (cola SPSC en CLAP; si está llena, coalesce y reintenta)
    virtual void setValue(ParamIndex index, float normalized, ChangeSource source) = 0;

    /// Gesto de un cliente (arrastre en UI o remoto). Se publica para que los demás clientes vean el control "tocado";
    /// no se envía al plugin. @thread main @owner sin transferencia @blocking no
    virtual void gesture(ParamIndex index, GesturePhase phase, ChangeSource source) = 0;

    /// Texto de un valor ("-18.0 dB") preguntando al plugin.
    /// @thread main @owner devuelve una copia @blocking sí (llama al plugin)
    virtual std::string valueToText(ParamIndex index, float normalized) const = 0;

    /// Valor normalizado a partir de texto; nullopt si el plugin no sabe convertirlo.
    /// @thread main @owner valor @blocking sí (llama al plugin)
    virtual std::optional<float> textToValue(ParamIndex index, std::string_view text) const = 0;

    /// Recoge cambios pendientes de cualquier origen, uno por parámetro (coalescidos). Devuelve cuántos escribió en
    /// `out`; repetir mientras devuelva out.size(). @thread main @owner escribe en el buffer del llamante @blocking no
    virtual std::size_t takeUpdates(std::span<ParamUpdate> out) = 0;

    /// Contador que sube cuando el plugin cambia su lista o sus metadatos de parámetros; main entonces relee size() e
    /// info() y publica la lista nueva. @thread any @owner valor @blocking rt
    virtual std::uint32_t layoutRevision() const noexcept = 0;
};
} // namespace backlinedsp
