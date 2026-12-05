#pragma once

// Instancia de plugin detrás de una interfaz única (WS-012 VST3/AU con JUCE, WS-014 CLAP). La implementación envuelve
// un juce::AudioPluginInstance (CLAP incluido, vía ClapPluginFormat: ADR-0001); sólo el código interno de core/src
// (p. ej. el host de editores) accede a JUCE, nunca esta cabecera.

#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/params/ParamTypes.h"
#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/plugins/PluginTypes.h"

#include <optional>
#include <span>

namespace backlinedsp
{
/// Umbral a partir del cual el motor avisa de que getState() de un plugin es lento. WS-003 midió 0,05-0,6 ms por
/// plugin con estados de 0,5-5 KB; los plugins con estado grande (samplers, IR) no se midieron.
inline constexpr int kSlowStateCallWarnMs = 5;

/// Una instancia cargada. Ciclo de vida: PluginFormat::instantiate() -> prepare() -> AudioGraph::adoptPlugin() ->
/// (en el grafo vivo) -> AudioGraph::retirePlugin() -> destrucción en main cuando ningún grafo compilado la usa.
/// El destructor descarga el binario del plugin: sólo en main y nunca con la instancia en un grafo vivo.
/// @thread ver métodos @owner AudioGraph desde adoptPlugin(); antes, el llamante de instantiate() @blocking ver métodos
class PluginInstance
{
public:
    virtual ~PluginInstance() = default;

    /// Descripción con la que se creó. @thread any @owner referencia prestada, inmutable @blocking rt
    virtual const PluginDescription& description() const noexcept = 0;

    /// Modelo de parámetros. @thread main @owner referencia prestada, misma vida que la instancia @blocking no
    virtual ParameterModel& parameters() noexcept = 0;

    /// Prepara para procesar y precalienta con un bloque de silencio (el primer bloque de algunos plugins supera el
    /// periodo de 64 muestras: SPIKE-juce-host, riesgo 6). false si el plugin no acepta el formato. Fuera del grafo
    /// vivo o con el callback parado. La latencia puede cambiar aquí: leerla después (riesgo 5).
    /// @thread main @owner sin transferencia @blocking sí (el plugin asigna memoria)
    virtual bool prepare(const ProcessSetup& setup) = 0;

    /// Libera lo de prepare(). Mismas condiciones. @thread main @owner sin transferencia @blocking sí
    virtual void release() = 0;

    /// Procesa in situ. Antes entrega los cambios pendientes de setValue() y después `recallEvents` (el recall gana si
    /// ambos tocan el mismo parámetro en el bloque). Los cambios que haga el plugin van a su ParameterModel. Un plugin
    /// que bloquee aquí rompe el tiempo real: se detecta con el plugin de tortura (WS-020).
    /// @thread audio (también main en el precalentamiento de prepare(), fuera del grafo vivo)
    /// @owner `io` y `recallEvents` prestados durante la llamada @blocking rt
    virtual void process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept = 0;

    /// Latencia actual en muestras (caché atómica). Si cambia, AudioGraph::runMaintenance() recompila el PDC.
    /// @thread any @owner valor @blocking rt
    virtual int latencySamples() const noexcept = 0;

    /// Estado opaco del plugin; nullopt si falla. Sólo en main: el host VST3 de JUCE lo exige (assert y
    /// MessageManagerLock). El motor cronometra cada llamada y avisa si pasa de kSlowStateCallWarnMs.
    /// @thread main @owner devuelve una copia @blocking sí (llama al plugin)
    virtual std::optional<PluginState> getState() = 0;

    /// Restaura un estado; false si el codec no corresponde o el plugin lo rechaza.
    /// @thread main @owner sin transferencia @blocking sí (llama al plugin)
    virtual bool setState(const PluginState& state) = 0;

    /// ¿Tiene editor gráfico propio? @thread main @owner valor @blocking no
    virtual bool hasEditor() const = 0;
};
} // namespace backlinedsp
