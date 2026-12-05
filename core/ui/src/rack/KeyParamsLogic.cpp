#include "backlinedsp/ui/rack/KeyParamsLogic.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace backlinedsp::ui
{
namespace
{
using Tokens = std::vector<std::string>;

/// Palabras del nombre: sin tildes ni mayúsculas, partido por todo lo que no sea letra o cifra y por los saltos de
/// minúscula a mayúscula ("OutputGain" -> output, gain).
Tokens tokenize(std::string_view name)
{
    std::string spaced;
    for (std::size_t i = 0; i < name.size(); ++i)
    {
        const char c = name[i];
        if (i > 0 && c >= 'A' && c <= 'Z' && name[i - 1] >= 'a' && name[i - 1] <= 'z')
            spaced += ' ';
        spaced += c;
    }
    const std::string folded = foldText(spaced);
    Tokens out;
    std::string cur;
    for (const char c : folded)
    {
        const auto uc = static_cast<unsigned char>(c);
        const bool word = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || uc >= 0x80;
        if (word)
            cur += c;
        else if (!cur.empty())
        {
            out.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty())
        out.push_back(std::move(cur));
    return out;
}

/// Una "palabra clave" puede escribirse de varias formas (sinónimos en español e inglés); cada forma es una secuencia
/// de palabras separadas por espacios que debe aparecer seguida en el nombre.
struct Keyword
{
    Keyword(std::vector<std::string_view> f) : forms(std::move(f))
    {
        // WS-150: las formas son constantes; se parten en palabras una sola vez (antes `matches` las volvía a partir en
        // cada comparación con cada candidato: 4,9 ms de los 8 ms de abrir la vista con 25 plugins).
        for (const auto form : forms)
            tokens.push_back(tokenize(form));
    }
    std::vector<std::string_view> forms;
    std::vector<Tokens> tokens; ///< `tokenize(form)` de cada forma, en el mismo orden
};

using Family = std::vector<Keyword>;

const Family& dynamicsFamily()
{
    static const Family f = {
        {{"threshold", "thresh", "umbral"}},
        {{"ratio", "relacion"}},
        {{"attack", "ataque"}},
        {{"release", "liberacion", "relajacion"}},
        {{"makeup", "make up", "gain", "ganancia"}},
        {{"mix", "mezcla", "dry wet", "wet"}},
    };
    return f;
}

const Family& eqFamily()
{
    static const Family f = {
        {{"low cut", "lowcut", "hpf", "high pass", "highpass", "paso alto", "corte graves"}},
        {{"gain", "ganancia"}},
        {{"freq", "frequency", "frecuencia"}},
        {{"q", "ancho", "bandwidth"}},
    };
    return f;
}

const Family& spaceFamily()
{
    static const Family f = {
        {{"size", "tamano", "room", "sala"}},
        {{"decay", "decaimiento", "caida"}},
        {{"time", "tiempo"}},
        {{"feedback", "realimentacion", "regeneracion"}},
        {{"predelay", "pre delay", "pre retardo"}},
        {{"mix", "mezcla", "dry wet", "wet"}},
    };
    return f;
}

const Family& genericFamily()
{
    static const Family f = {
        {{"input", "entrada"}},
        {{"output", "salida", "level", "nivel"}},
        {{"drive", "saturacion", "distorsion"}},
        {{"mix", "mezcla", "dry wet", "wet"}},
    };
    return f;
}

bool containsSequence(const Tokens& tokens, const Tokens& form)
{
    if (form.empty() || form.size() > tokens.size())
        return false;
    for (std::size_t i = 0; i + form.size() <= tokens.size(); ++i)
        if (std::equal(form.begin(), form.end(), tokens.begin() + static_cast<std::ptrdiff_t>(i)))
            return true;
    return false;
}

bool matches(const Tokens& tokens, const Keyword& keyword)
{
    for (const auto& form : keyword.tokens)
        if (containsSequence(tokens, form))
            return true;
    return false;
}

struct Candidate
{
    const ParamView* param = nullptr;
    Tokens tokens;
};

/// Cuántas palabras de la familia aparecen en algún candidato: decide a qué familia se parece el plugin.
int familyScore(const Family& family, const std::vector<Candidate>& candidates)
{
    int score = 0;
    for (const auto& kw : family)
        score +=
            std::any_of(candidates.begin(), candidates.end(), [&](const Candidate& c) { return matches(c.tokens, kw); })
                ? 1
                : 0;
    return score;
}

bool isBoolean(const ParamView& p) noexcept
{
    return paramIsBoolean(p);
}

bool isHostBypass(const ParamView& p, const Tokens& tokens)
{
    return p.bypass || std::find(tokens.begin(), tokens.end(), "bypass") != tokens.end();
}
} // namespace

std::vector<ParamId> chooseKeyParams(const std::vector<ParamView>& params, int max)
{
    max = std::clamp(max, 0, kMaxKeyParams);
    if (max == 0)
        return {};

    // (1) Candidatos: ni ocultos, ni de sólo lectura, ni el bypass del host. El nombre sin grupo ("Banda 1|Ganancia").
    std::vector<Candidate> candidates;
    for (const auto& p : params)
    {
        if (p.hidden || p.readOnly)
            continue;
        Candidate c;
        c.param = &p;
        c.tokens = tokenize(splitParamName(p.name).name);
        if (isHostBypass(p, c.tokens))
            continue;
        candidates.push_back(std::move(c));
    }

    std::vector<ParamId> chosen;
    std::vector<bool> used(candidates.size(), false);
    const auto take = [&](std::size_t i)
    {
        used[i] = true;
        chosen.push_back(candidates[i].param->id);
    };
    const auto takeFamily = [&](const Family& family)
    {
        for (const auto& kw : family)
        {
            if (static_cast<int>(chosen.size()) >= max)
                return;
            for (std::size_t i = 0; i < candidates.size(); ++i)
                if (!used[i] && matches(candidates[i].tokens, kw))
                {
                    take(i);
                    break;
                }
        }
    };

    // (2) La familia con más palabras presentes (empate: dinámica, EQ, espacio), luego los genéricos.
    struct Scored
    {
        const Family* family;
        int score;
    };
    const std::array<Scored, 3> scored = {Scored{&dynamicsFamily(), familyScore(dynamicsFamily(), candidates)},
                                          Scored{&eqFamily(), familyScore(eqFamily(), candidates)},
                                          Scored{&spaceFamily(), familyScore(spaceFamily(), candidates)}};
    const Scored* best = &scored[0];
    for (const auto& s : scored)
        if (s.score > best->score)
            best = &s;
    if (best->score >= 2)
        takeFamily(*best->family);
    takeFamily(genericFamily());

    // (3) Relleno con los primeros automatizables no booleanos hasta el tamaño por defecto.
    const auto fill = [&](int target, bool strict)
    {
        for (std::size_t i = 0; i < candidates.size() && static_cast<int>(chosen.size()) < std::min(target, max); ++i)
            if (!used[i] && (!strict || (candidates[i].param->automatable && !isBoolean(*candidates[i].param))))
                take(i);
    };
    fill(kDefaultKeyParams, true);
    // (4) Mínimo de dos si existen: ya vale cualquier candidato.
    fill(kMinKeyParams, false);
    return chosen;
}

bool KeyParamsProfile::persistable(const PluginRef& ref) noexcept
{
    return !ref.uid.empty();
}

std::vector<ParamId> KeyParamsProfile::resolve(const LibraryPrefs& prefs, const PluginRef& ref,
                                               const std::vector<ParamView>& params, int max)
{
    if (!persistable(ref))
        return chooseKeyParams(params, max);
    return resolve(prefs, keyOf(ref), params, max);
}

std::vector<ParamId> KeyParamsProfile::resolve(const LibraryPrefs& prefs, const PluginKey& key,
                                               const std::vector<ParamView>& params, int max)
{
    max = std::clamp(max, 0, kMaxKeyParams);
    const auto* stored = key.uid.empty() ? nullptr : prefs.keyParamsOf(key);
    if (stored == nullptr)
        return chooseKeyParams(params, max);

    std::vector<ParamId> out;
    for (const auto id : *stored)
    {
        const bool exists =
            std::any_of(params.begin(), params.end(), [&](const ParamView& p) { return p.id == id && !p.hidden; });
        if (exists && static_cast<int>(out.size()) < max)
            out.push_back(id);
    }
    const std::size_t wanted = std::min(stored->size(), static_cast<std::size_t>(max));
    if (out.size() < wanted) // algún parámetro desapareció: se completa con la heurística
        for (const auto id : chooseKeyParams(params, max))
        {
            if (out.size() >= wanted)
                break;
            if (std::find(out.begin(), out.end(), id) == out.end())
                out.push_back(id);
        }
    return out;
}

bool KeyParamsProfile::isCustom(const LibraryPrefs& prefs, const PluginRef& ref)
{
    return persistable(ref) && isCustom(prefs, keyOf(ref));
}

bool KeyParamsProfile::isCustom(const LibraryPrefs& prefs, const PluginKey& key)
{
    return !key.uid.empty() && prefs.keyParamsOf(key) != nullptr;
}

KeyToggleResult KeyParamsProfile::toggle(LibraryPrefs& prefs, const PluginKey& key,
                                         const std::vector<ParamView>& params, ParamId param)
{
    KeyToggleResult result;
    if (key.uid.empty())
        return result;
    const bool exists =
        std::any_of(params.begin(), params.end(), [&](const ParamView& p) { return p.id == param && !p.hidden; });
    auto current = resolve(prefs, key, params, kMaxKeyParams);
    const auto it = std::find(current.begin(), current.end(), param);
    if (it != current.end())
    {
        current.erase(it);
        result.pinned = false;
    }
    else
    {
        if (!exists)
            return result;
        current.push_back(param);
        if (static_cast<int>(current.size()) > kMaxKeyParams)
        {
            result.evicted = current.front();
            current.erase(current.begin());
        }
        result.pinned = true;
    }
    result.changed = true;
    prefs.setKeyParams(key, std::move(current));
    return result;
}

bool KeyParamsProfile::reset(LibraryPrefs& prefs, const PluginKey& key)
{
    return !key.uid.empty() && prefs.clearKeyParams(key);
}

std::optional<PluginKey> keyOfSlot(const SlotView& slot)
{
    const auto format = parsePluginFormat(slot.format);
    if (!format || slot.uid.empty())
        return std::nullopt;
    return PluginKey{*format, slot.uid};
}

void applyKeyParams(PluginScreenState& state, const std::vector<ParamId>& keyIds)
{
    state.keyParams.clear();
    for (const auto id : keyIds)
        if (std::any_of(state.params.begin(), state.params.end(),
                        [&](const ParamRow& r) { return r.param.id == id; }) &&
            std::find(state.keyParams.begin(), state.keyParams.end(), id) == state.keyParams.end())
            state.keyParams.push_back(id);
    for (auto& row : state.params)
        row.key = std::find(state.keyParams.begin(), state.keyParams.end(), row.param.id) != state.keyParams.end();
    if (state.keyParams.empty())
        return;

    // Recoloca: la sección "Clave" primero, en el orden del perfil; el resto sigue como estaba (sin repetirse).
    std::vector<ParamRow> reordered;
    reordered.reserve(state.params.size());
    for (const auto id : state.keyParams)
        for (const auto& row : state.params)
            if (row.param.id == id)
                reordered.push_back(row);
    std::vector<ParamGroup> groups;
    groups.push_back({"Clave", 0, static_cast<int>(reordered.size()), true});
    for (const auto& g : state.groups)
    {
        const int first = static_cast<int>(reordered.size());
        for (int i = 0; i < g.count; ++i)
        {
            const auto& row = state.params[static_cast<std::size_t>(g.first + i)];
            if (!row.key)
                reordered.push_back(row);
        }
        const int count = static_cast<int>(reordered.size()) - first;
        if (count > 0)
            groups.push_back({g.name, first, count, false});
    }
    state.params = std::move(reordered);
    state.groups = std::move(groups);
}

void fillChannelKeyParams(ChannelView& channel, const LibraryPrefs& prefs,
                          const std::function<std::vector<ParamView>(PluginId)>& paramsOf)
{
    for (auto& slot : channel.slots)
    {
        slot.keyParams.clear();
        if (slot.missing || !paramsOf)
            continue;
        const auto params = paramsOf(slot.id);
        if (const auto key = keyOfSlot(slot))
            slot.keyParams = KeyParamsProfile::resolve(prefs, *key, params);
        else
            slot.keyParams = chooseKeyParams(params);
    }
}

void fillSlotKeyParams(RackState& rack, const LibraryPrefs& prefs,
                       const std::function<std::vector<ParamView>(PluginId)>& paramsOf)
{
    for (auto& channel : rack.channels)
        fillChannelKeyParams(channel, prefs, paramsOf);
}
} // namespace backlinedsp::ui
