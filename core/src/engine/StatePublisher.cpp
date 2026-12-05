// WS-107: publicación incremental del documento de estado. Ver StatePublisher.h.

#include "engine/StatePublisher.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace backlinedsp
{
namespace
{
using json = nlohmann::json;

/// ¿Escribe el documento el mismo número? (stateFloat: los no finitos van como 0; -0 y 0 son iguales en JSON).
bool sameFloat(float a, float b) noexcept
{
    const float x = std::isfinite(a) ? a : 0.0f;
    const float y = std::isfinite(b) ? b : 0.0f;
    return x == y;
}

/// Token de JSON Pointer (RFC 6901): `~` -> `~0`, `/` -> `~1`.
std::string pointerToken(const std::string& raw)
{
    if (raw.find_first_of("~/") == std::string::npos)
        return raw;
    std::string out;
    out.reserve(raw.size() + 4);
    for (const char c : raw)
    {
        if (c == '~')
            out += "~0";
        else if (c == '/')
            out += "~1";
        else
            out += c;
    }
    return out;
}

std::string unescapeToken(const std::string& token)
{
    if (token.find('~') == std::string::npos)
        return token;
    std::string out;
    for (std::size_t i = 0; i < token.size(); ++i)
    {
        if (token[i] == '~' && i + 1 < token.size())
        {
            out += token[i + 1] == '1' ? '/' : '~';
            ++i;
        }
        else
            out += token[i];
    }
    return out;
}

void pushOp(json& ops, const char* op, std::string path, json value)
{
    ops.push_back({{"op", op}, {"path", std::move(path)}, {"value", std::move(value)}});
}

template <typename T, typename Key> bool hasDuplicateIds(const std::vector<T>& items, Key key)
{
    if (items.size() < 2)
        return false;
    std::vector<std::uint32_t> ids;
    ids.reserve(items.size());
    for (const auto& item : items)
        ids.push_back(key(item));
    std::sort(ids.begin(), ids.end());
    return std::adjacent_find(ids.begin(), ids.end()) != ids.end();
}

std::optional<std::uint32_t> gestureOf(const GestureMap& gestures, PluginId plugin, ParamId param)
{
    if (gestures.empty())
        return std::nullopt;
    const auto it = gestures.find({plugin.value, param.value});
    if (it == gestures.end())
        return std::nullopt;
    return it->second;
}

bool sameSnapshotPlugins(const std::vector<SnapshotPlugin>& a, const std::vector<SnapshotPlugin>& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].plugin != b[i].plugin || a[i].bypass != b[i].bypass || a[i].params.size() != b[i].params.size())
            return false;
        for (std::size_t j = 0; j < a[i].params.size(); ++j)
            if (a[i].params[j].id != b[i].params[j].id || !sameFloat(a[i].params[j].value, b[i].params[j].value))
                return false;
    }
    return true;
}

/// ¿Escribe el documento lo mismo para estos dos parámetros?
bool sameParam(const ParamProjection& p, std::optional<std::uint32_t> gesture, std::uint32_t id,
               const std::string& name, float value, const std::string& text, const std::string& unit,
               float defaultValue, int numSteps, ParamFlags flags, std::optional<std::uint32_t> cachedGesture)
{
    return p.id.value == id && p.name == name && sameFloat(p.value, value) && p.text == text && p.unit == unit &&
           sameFloat(p.defaultValue, defaultValue) && p.numSteps == numSteps &&
           (p.flags == flags || paramFlagsJson(p.flags) == paramFlagsJson(flags)) && gesture == cachedGesture;
}
} // namespace

StatePublisher::CachedPlugin StatePublisher::cachePlugin(const PluginModel& plugin, const GestureMap& gestures)
{
    CachedPlugin cached;
    cached.params.reserve(plugin.params.size());
    for (const auto& p : plugin.params)
    {
        CachedParam c;
        c.id = p.id.value;
        c.name = p.name;
        c.value = p.value;
        c.text = p.text;
        c.unit = p.unit;
        c.defaultValue = p.defaultValue;
        c.numSteps = p.numSteps;
        c.flags = p.flags;
        c.gesture = gestureOf(gestures, plugin.id, p.id);
        cached.params.push_back(std::move(c));
    }
    cached.duplicates = hasDuplicateIds(plugin.params, [](const ParamProjection& p) { return p.id.value; });
    return cached;
}

StatePublisher::CachedSnapshot StatePublisher::cacheSnapshot(const Snapshot& snapshot)
{
    CachedSnapshot cached;
    cached.plugins = snapshot.plugins;
    cached.duplicates = hasDuplicateIds(snapshot.plugins, [](const SnapshotPlugin& p) { return p.plugin.value; });
    for (const auto& plugin : snapshot.plugins)
        if (!cached.duplicates)
            cached.duplicates = hasDuplicateIds(plugin.params, [](const SnapshotParam& p) { return p.id.value; });
    return cached;
}

void StatePublisher::rebuild(const StateInputs& inputs)
{
    light_ = buildStateDocument(inputs, StateDetail::Light);
    document_ = buildStateDocument(inputs, StateDetail::Full);
    plugins_.clear();
    snapshots_.clear();
    for (const auto& plugin : inputs.session.plugins)
        plugins_[plugin.id.value] = cachePlugin(plugin, inputs.gestures);
    for (const auto& snapshot : inputs.session.snapshots)
        snapshots_[snapshot.id.value] = cacheSnapshot(snapshot);
}

void StatePublisher::reset(const StateInputs& inputs)
{
    rebuild(inputs);
}

void StatePublisher::diffPlugin(const PluginModel& plugin, const GestureMap& gestures, json& ops)
{
    const auto base = "/plugins/" + pointerToken(toString(plugin.id));
    const auto found = plugins_.find(plugin.id.value);
    if (found == plugins_.end()) // no debería pasar: el plugin ya estaba publicado sin caché
    {
        json holder = json::object();
        writePluginParams(holder, plugin, gestures);
        pushOp(ops, "add", base + "/paramOrder", std::move(holder["paramOrder"]));
        pushOp(ops, "add", base + "/params", std::move(holder["params"]));
        plugins_[plugin.id.value] = cachePlugin(plugin, gestures);
        return;
    }
    auto& cached = found->second;
    const auto& params = plugin.params;
    bool sameShape = !cached.duplicates && cached.params.size() == params.size();
    for (std::size_t i = 0; sameShape && i < params.size(); ++i)
        sameShape = cached.params[i].id == params[i].id.value;
    if (!sameShape)
    {
        // Otra lista de parámetros (plugin reemplazado, sesión cargada) o ids repetidos: si cambia algo, entera.
        auto fresh = cachePlugin(plugin, gestures);
        bool same = fresh.params.size() == cached.params.size();
        for (std::size_t i = 0; same && i < params.size(); ++i)
        {
            const auto& c = cached.params[i];
            same = sameParam(params[i], fresh.params[i].gesture, c.id, c.name, c.value, c.text, c.unit, c.defaultValue,
                             c.numSteps, c.flags, c.gesture);
        }
        if (!same)
        {
            json holder = json::object();
            writePluginParams(holder, plugin, gestures);
            pushOp(ops, "replace", base + "/paramOrder", std::move(holder["paramOrder"]));
            pushOp(ops, "replace", base + "/params", std::move(holder["params"]));
        }
        cached = std::move(fresh);
        return;
    }
    for (std::size_t i = 0; i < params.size(); ++i)
    {
        const auto& p = params[i];
        auto& c = cached.params[i];
        const auto gesture = gestureOf(gestures, plugin.id, p.id);
        if (sameParam(p, gesture, c.id, c.name, c.value, c.text, c.unit, c.defaultValue, c.numSteps, c.flags,
                      c.gesture))
        {
            c.value = p.value; // mismo número en el documento (p. ej. NaN y 0): se guarda el del modelo
            c.defaultValue = p.defaultValue;
            c.flags = p.flags;
            continue;
        }
        const auto path = base + "/params/" + pointerToken(toString(p.id));
        if (c.name != p.name)
            pushOp(ops, "replace", path + "/name", p.name);
        if (!sameFloat(c.value, p.value))
            pushOp(ops, "replace", path + "/value", stateFloat(p.value));
        if (c.text != p.text)
            pushOp(ops, "replace", path + "/text", p.text);
        if (c.unit != p.unit)
            pushOp(ops, "replace", path + "/unit", p.unit);
        if (!sameFloat(c.defaultValue, p.defaultValue))
            pushOp(ops, "replace", path + "/default", stateFloat(p.defaultValue));
        if (c.numSteps != p.numSteps)
            pushOp(ops, "replace", path + "/steps", p.numSteps);
        if (c.flags != p.flags)
            if (auto names = paramFlagsJson(p.flags); names != paramFlagsJson(c.flags))
                pushOp(ops, "replace", path + "/flags", std::move(names));
        if (c.gesture != gesture)
            pushOp(ops, "replace", path + "/gesture", paramGestureJson(gesture));
        c.name = p.name;
        c.value = p.value;
        c.text = p.text;
        c.unit = p.unit;
        c.defaultValue = p.defaultValue;
        c.numSteps = p.numSteps;
        c.flags = p.flags;
        c.gesture = gesture;
    }
}

void StatePublisher::diffSnapshot(const Snapshot& snapshot, json& ops)
{
    const auto base = "/snapshots/" + pointerToken(toString(snapshot.id)) + "/plugins";
    const auto found = snapshots_.find(snapshot.id.value);
    if (found == snapshots_.end())
    {
        pushOp(ops, "add", base, snapshotPluginsJson(snapshot));
        snapshots_[snapshot.id.value] = cacheSnapshot(snapshot);
        return;
    }
    auto& cached = found->second;
    bool sameShape = !cached.duplicates && cached.plugins.size() == snapshot.plugins.size();
    for (std::size_t i = 0; sameShape && i < snapshot.plugins.size(); ++i)
    {
        const auto& a = cached.plugins[i];
        const auto& b = snapshot.plugins[i];
        sameShape = a.plugin == b.plugin && a.params.size() == b.params.size();
        for (std::size_t j = 0; sameShape && j < b.params.size(); ++j)
            sameShape = a.params[j].id == b.params[j].id;
    }
    if (!sameShape)
    {
        if (!sameSnapshotPlugins(cached.plugins, snapshot.plugins))
            pushOp(ops, "replace", base, snapshotPluginsJson(snapshot));
        cached = cacheSnapshot(snapshot);
        return;
    }
    for (std::size_t i = 0; i < snapshot.plugins.size(); ++i)
    {
        auto& c = cached.plugins[i];
        const auto& s = snapshot.plugins[i];
        std::string pluginPath;
        const auto path = [&]() -> const std::string&
        {
            if (pluginPath.empty())
                pluginPath = base + "/" + pointerToken(toString(s.plugin));
            return pluginPath;
        };
        if (c.bypass != s.bypass)
        {
            pushOp(ops, "replace", path() + "/bypass", s.bypass);
            c.bypass = s.bypass;
        }
        for (std::size_t j = 0; j < s.params.size(); ++j)
        {
            if (!sameFloat(c.params[j].value, s.params[j].value))
                pushOp(ops, "replace", path() + "/params/" + pointerToken(toString(s.params[j].id)),
                       stateFloat(s.params[j].value));
            c.params[j].value = s.params[j].value;
        }
    }
}

void StatePublisher::injectHeavy(json& op, const std::string& path, const StateInputs& inputs)
{
    // Sólo `add`/`replace` de un plugin o snapshot entero (o de su colección, o de la raíz) llevan la parte pesada.
    const auto& session = inputs.session;
    const auto injectPlugin = [&](json& value, const std::string& key)
    {
        for (const auto& plugin : session.plugins)
            if (toString(plugin.id) == key)
            {
                writePluginParams(value, plugin, inputs.gestures);
                plugins_[plugin.id.value] = cachePlugin(plugin, inputs.gestures);
                return;
            }
        throw std::out_of_range("plugin sin modelo: " + key); // lo recoge update(): se reconstruye todo
    };
    const auto injectSnapshot = [&](json& value, const std::string& key)
    {
        for (const auto& snapshot : session.snapshots)
            if (toString(snapshot.id) == key)
            {
                value["plugins"] = snapshotPluginsJson(snapshot);
                snapshots_[snapshot.id.value] = cacheSnapshot(snapshot);
                return;
            }
        throw std::out_of_range("snapshot sin modelo: " + key);
    };
    auto& value = op["value"];
    if (path.empty())
    {
        if (value.contains("plugins"))
            for (auto& [key, plugin] : value["plugins"].items())
                injectPlugin(plugin, key);
        if (value.contains("snapshots"))
            for (auto& [key, snapshot] : value["snapshots"].items())
                injectSnapshot(snapshot, key);
    }
    else if (path == "/plugins")
    {
        for (auto& [key, plugin] : value.items())
            injectPlugin(plugin, key);
    }
    else if (path == "/snapshots")
    {
        for (auto& [key, snapshot] : value.items())
            injectSnapshot(snapshot, key);
    }
    else if (path.rfind("/plugins/", 0) == 0 && path.find('/', 9) == std::string::npos)
        injectPlugin(value, unescapeToken(path.substr(9)));
    else if (path.rfind("/snapshots/", 0) == 0 && path.find('/', 11) == std::string::npos)
        injectSnapshot(value, unescapeToken(path.substr(11)));
}

json StatePublisher::update(const StateInputs& inputs)
{
    const auto& session = inputs.session;
    const bool duplicateIds = hasDuplicateIds(session.plugins, [](const PluginModel& p) { return p.id.value; }) ||
                              hasDuplicateIds(session.snapshots, [](const Snapshot& s) { return s.id.value; });
    if (!duplicateIds)
    {
        try
        {
            auto light = buildStateDocument(inputs, StateDetail::Light);
            json ops = json::diff(light_, light);

            // 1. Plugins y snapshots nuevos (o la raíz): el valor de su `add` lleva también la parte pesada.
            std::set<std::uint32_t> freshPlugins;
            std::set<std::uint32_t> freshSnapshots;
            bool allPlugins = false;
            bool allSnapshots = false;
            for (auto& op : ops)
            {
                if (op.at("op").get_ref<const std::string&>() == "remove")
                    continue;
                const auto path = op.at("path").get<std::string>();
                injectHeavy(op, path, inputs);
                if (path.empty())
                    allPlugins = allSnapshots = true;
                else if (path == "/plugins")
                    allPlugins = true;
                else if (path == "/snapshots")
                    allSnapshots = true;
                else if (path.rfind("/plugins/", 0) == 0 && path.find('/', 9) == std::string::npos)
                {
                    const auto id = parsePluginId(unescapeToken(path.substr(9)));
                    if (id)
                        freshPlugins.insert(id->value);
                }
                else if (path.rfind("/snapshots/", 0) == 0 && path.find('/', 11) == std::string::npos)
                {
                    const auto id = parseSnapshotId(unescapeToken(path.substr(11)));
                    if (id)
                        freshSnapshots.insert(id->value);
                }
            }

            // 2. Los que ya estaban: comparación a nivel de modelo contra lo último publicado.
            for (const auto& plugin : session.plugins)
                if (!allPlugins && freshPlugins.count(plugin.id.value) == 0)
                    diffPlugin(plugin, inputs.gestures, ops);
            for (const auto& snapshot : session.snapshots)
                if (!allSnapshots && freshSnapshots.count(snapshot.id.value) == 0)
                    diffSnapshot(snapshot, ops);
            std::erase_if(plugins_,
                          [&](const auto& entry)
                          {
                              return std::none_of(session.plugins.begin(), session.plugins.end(),
                                                  [&](const PluginModel& p) { return p.id.value == entry.first; });
                          });
            std::erase_if(snapshots_,
                          [&](const auto& entry)
                          {
                              return std::none_of(session.snapshots.begin(), session.snapshots.end(),
                                                  [&](const Snapshot& s) { return s.id.value == entry.first; });
                          });

            if (!ops.empty())
                document_.patch_inplace(ops);
            light_ = std::move(light);
            return ops;
        }
        catch (const std::exception&) // json::exception o un plugin sin modelo: no debería pasar (tests)
        {
            ++fallbacks_;
            rebuild(inputs);
            json ops = json::array();
            ops.push_back({{"op", "replace"}, {"path", ""}, {"value", document_}});
            return ops;
        }
    }

    // Ids repetidos en la sesión (no debería pasar): el camino exacto de antes de WS-107.
    auto fresh = buildStateDocument(inputs, StateDetail::Full);
    json ops = json::diff(document_, fresh);
    rebuild(inputs);
    return ops;
}
} // namespace backlinedsp
