#pragma once

// WS-107: publicación incremental del documento de estado (docs/protocol.md, secciones 3 y 4). No es API pública.
//
// Hasta WS-107, cada orden y cada tick con cambios reconstruía el documento entero con buildStateDocument() y lo
// comparaba con json::diff. El documento crece con los parámetros de los plugins (Saturn 2 expone 949; Pro-Q 4, 512)
// y con los valores guardados en cada snapshot: con una sesión real (1 100 parámetros, 215 KB de estado) eran 8-12 ms
// del hilo main por `param.set` y 114 ms con 11 100 parámetros (2 MB), y el motor dejaba de responder con param.set a
// 20 Hz sobre 8 parámetros (prueba de resistencia de WS-107).
//
// Ahora la parte ligera (todo salvo `plugins.<id>.params`/`paramOrder` y `snapshots.<id>.plugins`) se construye y se
// compara como antes, y la pesada se compara a nivel de modelo (ParamProjection, SnapshotPlugin) contra la copia de lo
// último publicado: el coste depende de lo que cambió y del número de parámetros sólo con comparaciones de valores, sin
// construir JSON. El documento completo (el de state.full) se mantiene aplicándole el propio parche y es igual al de
// buildStateDocument() (lo comprueban los tests, también tras cargar, quitar y reemplazar plugins y snapshots).

#include "engine/StateDocument.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace backlinedsp
{
/// Último documento publicado y el parche hasta el siguiente. @thread main @owner composition root del motor
/// (EngineImpl)
/// @blocking no
class StatePublisher
{
public:
    /// Construye el documento completo y olvida lo anterior (arranque del motor). @thread main @owner sin transferencia
    /// @blocking no (CPU, proporcional al documento)
    void reset(const StateInputs& inputs);

    /// Parche JSON (RFC 6902: add, replace, remove; como json::diff) desde lo último publicado hasta `inputs`; lo
    /// aplica a document() y lo devuelve. Vacío si nada cambió. Las operaciones de la parte pesada reemplazan hojas
    /// (`/plugins/pl2/params/1001/value`) o, si cambió la lista de parámetros, `params` y `paramOrder` enteros.
    /// @thread main @owner devuelve una copia @blocking no (CPU, proporcional a lo que cambió)
    nlohmann::json update(const StateInputs& inputs);

    /// Documento completo publicado: lo que se envía en `state.full`. @thread main @owner préstamo hasta el siguiente
    /// update() o reset() @blocking rt
    [[nodiscard]] const nlohmann::json& document() const noexcept
    {
        return document_;
    }

    /// Veces que un parche no se pudo aplicar y se reconstruyó el documento (red de seguridad; debe ser 0).
    /// @thread main @owner valor @blocking rt
    [[nodiscard]] std::uint64_t fallbacks() const noexcept
    {
        return fallbacks_;
    }

private:
    struct CachedParam
    {
        std::uint32_t id = 0;
        std::string name;
        float value = 0.0f;
        std::string text;
        std::string unit;
        float defaultValue = 0.0f;
        int numSteps = 0;
        ParamFlags flags = ParamFlags::None;
        std::optional<std::uint32_t> gesture;
    };
    struct CachedPlugin
    {
        std::vector<CachedParam> params;
        bool duplicates = false; ///< ids repetidos: el JSON se queda con el último; ante cualquier cambio, todo entero
    };
    struct CachedSnapshot
    {
        std::vector<SnapshotPlugin> plugins;
        bool duplicates = false;
    };

    static CachedPlugin cachePlugin(const PluginModel& plugin, const GestureMap& gestures);
    static CachedSnapshot cacheSnapshot(const Snapshot& snapshot);
    void injectHeavy(nlohmann::json& op, const std::string& path, const StateInputs& inputs);
    void diffPlugin(const PluginModel& plugin, const GestureMap& gestures, nlohmann::json& ops);
    void diffSnapshot(const Snapshot& snapshot, nlohmann::json& ops);
    void rebuild(const StateInputs& inputs);

    nlohmann::json light_ = nlohmann::json::object();
    nlohmann::json document_ = nlohmann::json::object();
    std::map<std::uint32_t, CachedPlugin> plugins_;
    std::map<std::uint32_t, CachedSnapshot> snapshots_;
    std::uint64_t fallbacks_ = 0;
};
} // namespace backlinedsp
