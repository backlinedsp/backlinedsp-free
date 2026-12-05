#pragma once

// WS-074: parámetros clave de un plugin (los 2 a 8 que enseña el mini-panel de la tarjeta, ADR-0010). Lógica pura, sin
// JUCE. Primero una heurística determinista sobre los parámetros proyectados; encima, un perfil del usuario por tipo de
// plugin (formato + uid) guardado en LibraryPrefs: preferencia de UI que vale en todos los racks y sesiones y que no
// toca el audio ni la sesión (también se edita en modo SHOW).

#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"

#include <functional>
#include <optional>
#include <vector>

namespace backlinedsp::ui
{
inline constexpr int kMinKeyParams = 2;     ///< la heurística no devuelve menos si existen
inline constexpr int kMaxKeyParams = 8;     ///< tope del mini-panel y del perfil del usuario
inline constexpr int kDefaultKeyParams = 4; ///< la heurística rellena hasta aquí si las familias no llegan

/// Heurística inicial. Orden: (1) excluye ocultos, de sólo lectura y los de bypass del host; (2) detecta la familia
/// (dinámica, EQ, reverb/delay) por los nombres normalizados (sin tildes ni mayúsculas, español e inglés) y toma, en el
/// orden de la familia, el primer parámetro que casa con cada palabra; después los genéricos (entrada, salida, drive,
/// mezcla); (3) si quedan menos de `kDefaultKeyParams`, rellena con los primeros automatizables no booleanos; (4) nunca
/// más de `max` ni menos de `kMinKeyParams` si existen. Determinista: mismos parámetros, mismo resultado.
[[nodiscard]] std::vector<ParamId> chooseKeyParams(const std::vector<ParamView>& params, int max = kMaxKeyParams);

/// Resultado de fijar o quitar un pin "Clave".
struct KeyToggleResult
{
    bool changed = false;           ///< false si el parámetro no existe o el plugin no se puede identificar
    bool pinned = false;            ///< estado nuevo del parámetro
    std::optional<ParamId> evicted; ///< el más antiguo, que salió al superarse `kMaxKeyParams`
};

class KeyParamsProfile
{
public:
    /// El plugin tiene identidad estable (uid no vacío); sin ella el perfil no se puede guardar.
    [[nodiscard]] static bool persistable(const PluginRef& ref) noexcept;

    /// Perfil del usuario si existe y sus parámetros siguen existiendo (los que faltan se descartan y se rellena con la
    /// heurística hasta el tamaño que tenía); si no, la heurística. Nunca más de `max`.
    [[nodiscard]] static std::vector<ParamId> resolve(const LibraryPrefs& prefs, const PluginRef& ref,
                                                      const std::vector<ParamView>& params, int max = kMaxKeyParams);
    [[nodiscard]] static std::vector<ParamId> resolve(const LibraryPrefs& prefs, const PluginKey& key,
                                                      const std::vector<ParamView>& params, int max = kMaxKeyParams);
    /// El usuario ha editado las claves de este tipo de plugin (hay perfil guardado).
    [[nodiscard]] static bool isCustom(const LibraryPrefs& prefs, const PluginRef& ref);
    [[nodiscard]] static bool isCustom(const LibraryPrefs& prefs, const PluginKey& key);

    /// Fija o quita `param`. Parte de lo que se ve ahora (heurística o perfil) y guarda al instante. Al fijar con ocho
    /// ya fijados sale el más antiguo.
    static KeyToggleResult toggle(LibraryPrefs& prefs, const PluginKey& key, const std::vector<ParamView>& params,
                                  ParamId param);
    /// "Restablecer claves": borra el perfil y vuelve a la heurística. false si no había perfil.
    static bool reset(LibraryPrefs& prefs, const PluginKey& key);
};

/// Clave de biblioteca de un slot (formato + uid); nullopt si el formato o el uid no son válidos.
[[nodiscard]] std::optional<PluginKey> keyOfSlot(const SlotView& slot);

/// Pone `keyParams`, marca `key` en las filas y recoloca `params`/`groups`: la sección "Clave" (en el orden de
/// `keyIds`) va primero y el resto conserva su agrupación y orden. Ids que no estén entre los visibles se ignoran.
void applyKeyParams(PluginScreenState& state, const std::vector<ParamId>& keyIds);

/// Rellena `SlotView::keyParams` de todos los slots con `KeyParamsProfile::resolve`. `paramsOf` da los parámetros de un
/// plugin (p. ej. `source.pluginDetail(id).params`). Para WS-073/075.
void fillSlotKeyParams(RackState& rack, const LibraryPrefs& prefs,
                       const std::function<std::vector<ParamView>(PluginId)>& paramsOf);
/// WS-073: lo mismo para un solo canal (la zona de tarjetas de una tira no copia todo el RackState).
void fillChannelKeyParams(ChannelView& channel, const LibraryPrefs& prefs,
                          const std::function<std::vector<ParamView>(PluginId)>& paramsOf);
} // namespace backlinedsp::ui
