#pragma once

// Formatos de plugin detrás de una interfaz común (WS-012 VST3/AU, WS-014 CLAP). Cada implementación envuelve un
// juce::AudioPluginFormat en core/src/plugins. Una edición puede aportar formatos propios por
// EngineOptions::pluginFormats, no por ModuleRegistry (WS-260 e2).

#include "backlinedsp/plugins/PluginInstance.h"
#include "backlinedsp/plugins/PluginTypes.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Respuesta de PluginFormat::instantiate(): la instancia (sin preparar) o nullptr y el motivo.
/// @thread main @owner el callback recibe la propiedad de la instancia @blocking no
using InstantiateCallback = std::function<void(std::unique_ptr<PluginInstance> instance, std::string error)>;

/// Un formato de plugin. @thread ver métodos @owner PluginFormatRegistry @blocking ver métodos
class PluginFormat
{
public:
    virtual ~PluginFormat() = default;

    /// Formato que implementa. @thread any @owner valor @blocking rt
    virtual PluginFormatId id() const noexcept = 0;

    /// Carpetas estándar del SO para este formato (raíces simbólicas de ADR-0004 §4).
    /// @thread any @owner devuelve una copia @blocking no
    virtual std::vector<std::filesystem::path> defaultSearchPaths() const = 0;

    /// Plugins que contiene un archivo o bundle. Carga el binario: puede colgarse o tirar el proceso, por eso sólo se
    /// llama dentro del proceso escáner (WS-013), nunca en el motor.
    /// @thread scan (proceso escáner) @owner devuelve una copia @blocking sí (carga el binario)
    virtual std::vector<PluginDescription> describeFile(const std::filesystem::path& file) = 0;

    /// Crea una instancia. `done` se llama siempre en main y una sola vez. VST3 y CLAP pueden resolver dentro de la
    /// llamada; AUv3 resuelve más tarde (instanciación asíncrona obligatoria en macOS).
    /// @thread main @owner la instancia pasa al callback @blocking sí (VST3/CLAP cargan el binario en la llamada)
    virtual void instantiate(const PluginDescription& description, const ProcessSetup& setup,
                             InstantiateCallback done) = 0;
};

/// Formatos disponibles en el motor. Implementa WS-012.
/// @thread main @owner composition root del motor @blocking no
class PluginFormatRegistry
{
public:
    /// Añade un formato; sustituye al que tenga el mismo id (así un módulo opcional envuelve al nativo).
    /// @thread main @owner toma la propiedad de `format` @blocking no
    void add(std::unique_ptr<PluginFormat> format);

    /// Formato por id; nullptr si no está (p. ej. AU fuera de macOS).
    /// @thread main @owner puntero prestado, válido hasta el destructor del registro o el próximo add() @blocking no
    PluginFormat* find(PluginFormatId id) const noexcept;

    /// Ids registrados. @thread main @owner devuelve una copia @blocking no
    std::vector<PluginFormatId> ids() const;

private:
    std::vector<std::unique_ptr<PluginFormat>> formats_;
};

/// Formatos integrados en este SO: VST3, CLAP y AU (sólo macOS). Implementa WS-012 (CLAP: WS-014).
/// @thread main @owner el llamante recibe la propiedad @blocking no
std::vector<std::unique_ptr<PluginFormat>> createBuiltInPluginFormats();
} // namespace backlinedsp
