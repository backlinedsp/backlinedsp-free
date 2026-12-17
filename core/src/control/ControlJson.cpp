// JSON del mapa de control (WS-018). Ver ControlJson.h.

#include "control/ControlJson.h"

#include "protocol/EngineTexts.h" // WS-334 (fase 4ab, C3)

#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>

namespace backlinedsp
{
namespace
{
using json = nlohmann::ordered_json;

/// float -> JSON con la representación decimal más corta que vuelve al mismo float (0.3f -> 0.3).
json jsonFloat(float value)
{
    if (!std::isfinite(value))
        return 0.0;
    char buffer[32];
    const auto [end, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
    if (ec != std::errc{})
        return static_cast<double>(value);
    return std::stod(std::string(buffer, end));
}

json actionToJson(const ControlAction& action)
{
    json out = json::object();
    switch (action.kind)
    {
    case ControlActionKind::RecallSnapshot:
        out["kind"] = "recallSnapshot";
        out["snapshot"] = toString(action.snapshot);
        break;
    case ControlActionKind::StepSnapshot:
        out["kind"] = "stepSnapshot";
        out["step"] = action.step < 0 ? -1 : 1;
        break;
    case ControlActionKind::SetParam:
        out["kind"] = "setParam";
        out["node"] = toString(action.param.plugin);
        out["param"] = toString(action.param.param);
        out["min"] = jsonFloat(action.min);
        out["max"] = jsonFloat(action.max);
        out["inverted"] = action.inverted;
        break;
    case ControlActionKind::SetBypass:
        out["kind"] = "setBypass";
        out["node"] = toString(action.plugin);
        break;
    case ControlActionKind::SetMute:
        out["kind"] = "setMute";
        out["channel"] = toString(action.channel);
        break;
    case ControlActionKind::Panic: // WS-050
        out["kind"] = "panic";
        break;
    }
    return out;
}

const json* find(const json& object, const char* key)
{
    const auto it = object.find(key);
    return it == object.end() ? nullptr : &*it;
}

bool readString(const json& object, const char* key, std::string& out, std::string& problem)
{
    const auto* v = find(object, key);
    if (!v)
    {
        problem = std::string("falta \"") + key + "\"";
        return false;
    }
    if (!v->is_string())
    {
        problem = std::string("\"") + key + "\" debe ser texto";
        return false;
    }
    out = v->get<std::string>();
    return true;
}

bool readUnit(const json& object, const char* key, float fallback, float& out, std::string& problem)
{
    const auto* v = find(object, key);
    if (!v)
    {
        out = fallback;
        return true;
    }
    if (!v->is_number())
    {
        problem = std::string("\"") + key + "\" debe ser un número";
        return false;
    }
    const double value = v->get<double>();
    if (!(value >= 0.0 && value <= 1.0))
    {
        problem = std::string("\"") + key + "\" debe estar entre 0 y 1";
        return false;
    }
    out = static_cast<float>(value);
    return true;
}

std::optional<ControlAction> actionFromJson(const json& object, std::string& problem)
{
    if (!object.is_object())
    {
        problem = "action debe ser un objeto";
        return std::nullopt;
    }
    std::string kind;
    if (!readString(object, "kind", kind, problem))
        return std::nullopt;
    ControlAction action;
    std::string text;
    if (kind == "recallSnapshot")
    {
        action.kind = ControlActionKind::RecallSnapshot;
        if (!readString(object, "snapshot", text, problem))
            return std::nullopt;
        const auto id = parseSnapshotId(text);
        if (!id)
        {
            problem = "snapshot no válido \"" + text + "\"";
            return std::nullopt;
        }
        action.snapshot = *id;
    }
    else if (kind == "stepSnapshot")
    {
        action.kind = ControlActionKind::StepSnapshot;
        const auto* v = find(object, "step");
        if (!v || !v->is_number_integer() || (v->get<int>() != 1 && v->get<int>() != -1))
        {
            problem = "step debe ser 1 o -1";
            return std::nullopt;
        }
        action.step = v->get<int>();
    }
    else if (kind == "setParam")
    {
        action.kind = ControlActionKind::SetParam;
        std::string paramText;
        if (!readString(object, "node", text, problem) || !readString(object, "param", paramText, problem))
            return std::nullopt;
        const auto plugin = parsePluginId(text);
        const auto param = parseParamId(paramText);
        if (!plugin || !param)
        {
            problem = "node o param no válidos";
            return std::nullopt;
        }
        action.param = {*plugin, *param};
        if (!readUnit(object, "min", 0.0f, action.min, problem) || !readUnit(object, "max", 1.0f, action.max, problem))
            return std::nullopt;
        if (const auto* v = find(object, "inverted"))
        {
            if (!v->is_boolean())
            {
                problem = "inverted debe ser booleano";
                return std::nullopt;
            }
            action.inverted = v->get<bool>();
        }
    }
    else if (kind == "setBypass")
    {
        action.kind = ControlActionKind::SetBypass;
        if (!readString(object, "node", text, problem))
            return std::nullopt;
        const auto id = parsePluginId(text);
        if (!id)
        {
            problem = "node no válido \"" + text + "\"";
            return std::nullopt;
        }
        action.plugin = *id;
    }
    else if (kind == "setMute")
    {
        action.kind = ControlActionKind::SetMute;
        if (!readString(object, "channel", text, problem))
            return std::nullopt;
        const auto id = parseChannelId(text);
        if (!id)
        {
            problem = "channel no válido \"" + text + "\"";
            return std::nullopt;
        }
        action.channel = *id;
    }
    else if (kind == "panic") // WS-050: sin campos
        action.kind = ControlActionKind::Panic;
    else
    {
        problem = "acción desconocida \"" + kind + "\"";
        return std::nullopt;
    }
    return action;
}

bool readPort(const json& object, const char* key, long long minPort, std::uint16_t& out, std::string& problem)
{
    const auto* v = find(object, key);
    if (!v)
        return true;
    if (!v->is_number_integer() || v->get<long long>() < minPort || v->get<long long>() > 65535)
    {
        problem = std::string("\"") + key + "\" debe ser un puerto " + std::to_string(minPort) + "-65535";
        return false;
    }
    out = static_cast<std::uint16_t>(v->get<long long>());
    return true;
}
} // namespace

json controlActionToJson(const ControlAction& action)
{
    return actionToJson(action);
}

std::optional<ControlAction> controlActionFromJson(const json& object, std::string& problem)
{
    return actionFromJson(object, problem);
}

json bindingToJson(const Binding& binding)
{
    json out = json::object();
    out["id"] = bindingIdToString(binding.id);
    out["label"] = binding.label;
    out["source"] = toString(binding.source);
    out["action"] = actionToJson(binding.action);
    return out;
}

std::optional<Binding> bindingFromJson(const json& object, std::string& problem)
{
    if (!object.is_object())
    {
        problem = "el binding debe ser un objeto";
        return std::nullopt;
    }
    Binding binding;
    std::string text;
    if (!readString(object, "id", text, problem))
        return std::nullopt;
    const auto id = parseBindingId(text);
    if (!id)
    {
        problem = "id de binding no válido \"" + text + "\"";
        return std::nullopt;
    }
    binding.id = *id;
    if (const auto* v = find(object, "label"); v && v->is_string())
        binding.label = v->get<std::string>();
    if (!readString(object, "source", text, problem))
        return std::nullopt;
    const auto source = parseMidiSource(text);
    if (!source)
    {
        problem = "origen MIDI no válido \"" + text + "\"";
        return std::nullopt;
    }
    binding.source = *source;
    const auto* action = find(object, "action");
    if (!action)
    {
        problem = "falta \"action\"";
        return std::nullopt;
    }
    const auto parsed = actionFromJson(*action, problem);
    if (!parsed)
        return std::nullopt;
    binding.action = *parsed;
    return binding;
}

namespace
{
json oscToJson(const OscSettings& osc)
{
    json out = json::object();
    out["enabled"] = osc.enabled;
    out["inPort"] = osc.inPort;
    out["outHost"] = osc.outHost;
    out["outPort"] = osc.outPort;
    return out;
}
} // namespace

/// WS-195: añade al objeto las claves desconocidas guardadas (texto JSON de un objeto); gana la clave conocida.
void appendUnknownKeys(json& object, const std::string& unknown)
{
    if (unknown.empty())
        return;
    const auto extra = json::parse(unknown, nullptr, false);
    if (!extra.is_object())
        return;
    for (auto it = extra.begin(); it != extra.end(); ++it)
        if (!object.contains(it.key()))
            object[it.key()] = it.value();
}

/// Texto JSON con las claves de `object` que no están en `known` ("" si no hay).
std::string collectUnknownKeys(const json& object, const std::set<std::string, std::less<>>& known)
{
    json extra = json::object();
    for (auto it = object.begin(); it != object.end(); ++it)
        if (!known.contains(it.key()))
            extra[it.key()] = it.value();
    return extra.empty() ? std::string() : extra.dump();
}

/// Claves conocidas de una acción según su `kind` (las demás son desconocidas y se conservan).
std::set<std::string, std::less<>> knownActionKeys(const std::string& kind)
{
    if (kind == "recallSnapshot")
        return {"kind", "snapshot"};
    if (kind == "stepSnapshot")
        return {"kind", "step"};
    if (kind == "setParam")
        return {"kind", "node", "param", "min", "max", "inverted"};
    if (kind == "setBypass")
        return {"kind", "node"};
    if (kind == "setMute")
        return {"kind", "channel"};
    return {"kind"};
}

/// Forma de sesión de un binding: la de estado más lo desconocido (WS-195). El estado publicado no lo lleva.
json bindingToSessionJson(const Binding& binding)
{
    auto out = bindingToJson(binding);
    appendUnknownKeys(out["action"], binding.actionUnknown);
    appendUnknownKeys(out, binding.unknown);
    return out;
}

json controlToJson(const ControlMap& map)
{
    json out = json::object();
    out["midiDevice"] = map.midiDevice;
    json bindings = json::array();
    for (const auto& binding : map.bindings)
        bindings.push_back(bindingToSessionJson(binding));
    for (const auto& foreign : map.foreignBindings) // WS-195: las desconocidas, al final y tal cual
        if (const auto parsed = json::parse(foreign, nullptr, false); parsed.is_object())
            bindings.push_back(parsed);
    out["bindings"] = std::move(bindings);
    auto osc = oscToJson(map.osc);
    appendUnknownKeys(osc, map.oscUnknown);
    out["osc"] = std::move(osc);
    out["nextBindingId"] = map.nextBindingId;
    appendUnknownKeys(out, map.unknown);
    return out;
}

json controlToStateJson(const ControlMap& map)
{
    json out = json::object();
    out["midiDevice"] = map.midiDevice;
    json order = json::array();
    json bindings = json::object();
    for (const auto& binding : map.bindings)
    {
        const auto id = bindingIdToString(binding.id);
        order.push_back(id);
        auto entry = bindingToJson(binding);
        entry.erase("id");
        bindings[id] = std::move(entry);
    }
    out["bindingOrder"] = std::move(order);
    out["bindings"] = std::move(bindings);
    out["osc"] = oscToJson(map.osc);
    return out;
}

namespace
{
/// WS-195: un binding de la sesión es válido, DESCONOCIDO (de una versión posterior: se conserva entero) o inválido.
enum class BindingKind
{
    Valid,
    Foreign,
    Invalid
};

/// WS-232: cómo llamar a una asignación en un aviso: «Asignación MIDI CC 20 omni» por su origen (lo que el usuario ve);
/// si no se lee, «Asignación n.º 3» (su posición en la lista). Sin ids internos ni nombres de claves. WS-334 (fase 4ab,
/// C3): es una pieza que el cliente traduce.
engine_texts::Cause bindingLabel(const json& item, std::size_t index)
{
    if (item.is_object())
        if (const auto* v = find(item, "source"); v != nullptr && v->is_string())
        {
            if (const auto source = parseMidiSource(v->get<std::string>()))
            {
                const char* kind = source->kind == MidiSourceKind::ProgramChange ? "pc"
                                   : source->kind == MidiSourceKind::Note        ? "note"
                                                                                 : "cc";
                return engine_texts::sessionBindingMidi(kind, source->number, source->channel,
                                                        source->bank ? *source->bank : -1);
            }
        }
    return engine_texts::sessionBindingIndex(index + 1);
}

/// WS-232: el MOTIVO (sin «se descarta»; lo añade quien avisa) por el que una acción conocida no vale, con palabras.
/// WS-334: la forma de `engine.cause.session.control.problem.*`.
const char* actionProblemForm(const std::string& kind)
{
    if (kind == "recallSnapshot")
        return "cue";
    if (kind == "stepSnapshot")
        return "step";
    if (kind == "setParam")
        return "param";
    if (kind == "setBypass")
        return "plugin";
    if (kind == "setMute")
        return "channel";
    return "action";
}

/// `problem` sale con el motivo en lenguaje llano (WS-232): sin nombres de claves ni «binding».
BindingKind classifyBinding(const json& object, Binding& binding, std::uint32_t& foreignId,
                            engine_texts::Cause& problem)
{
    std::string detail; // el texto técnico de readString/bindingFromJson no se enseña
    if (!object.is_object())
    {
        problem = engine_texts::sessionControlProblem("notBinding");
        return BindingKind::Invalid;
    }
    std::string text;
    if (!readString(object, "id", text, detail))
    {
        problem = engine_texts::sessionControlProblem("noId");
        return BindingKind::Invalid;
    }
    const auto id = parseBindingId(text);
    if (!id)
    {
        problem = engine_texts::sessionControlProblem("badId", text);
        return BindingKind::Invalid;
    }
    std::string source;
    if (!readString(object, "source", source, detail))
    {
        problem = engine_texts::sessionControlProblem("noSource");
        return BindingKind::Invalid;
    }
    const auto* action = find(object, "action");
    if (!action)
    {
        problem = engine_texts::sessionControlProblem("noAction");
        return BindingKind::Invalid;
    }
    if (!action->is_object())
    {
        problem = engine_texts::sessionControlProblem("badAction");
        return BindingKind::Invalid;
    }
    std::string kind;
    if (!readString(*action, "kind", kind, detail))
    {
        problem = engine_texts::sessionControlProblem("noKind");
        return BindingKind::Invalid;
    }
    const auto type = source.substr(0, source.find(':'));
    const bool knownSource = type == "pc" || type == "note" || type == "cc";
    const bool knownKind = kind == "recallSnapshot" || kind == "stepSnapshot" || kind == "setParam" ||
                           kind == "setBypass" || kind == "setMute" || kind == "panic";
    if (!knownSource || !knownKind)
    {
        foreignId = *id;
        return BindingKind::Foreign;
    }
    auto parsed = bindingFromJson(object, detail);
    if (!parsed)
    {
        problem = engine_texts::sessionControlProblem(parseMidiSource(source) ? actionProblemForm(kind) : "source");
        return BindingKind::Invalid;
    }
    binding = std::move(*parsed);
    binding.unknown = collectUnknownKeys(object, {"id", "label", "source", "action"});
    binding.actionUnknown = collectUnknownKeys(*action, knownActionKeys(kind));
    return BindingKind::Valid;
}
} // namespace

ControlMap controlFromJson(const json& object, std::vector<std::string>& problems,
                           std::vector<std::pair<std::size_t, std::string>>* kept,
                           std::vector<std::string>* problemArgs)
{
    ControlMap map;
    // WS-334 (fase 4ab, C3): cada problema lleva el español de siempre y, paralelos, los `args` que lo recomponen.
    const auto report = [&](const engine_texts::EngineText& text)
    {
        problems.push_back(text.message);
        if (problemArgs != nullptr)
            problemArgs->push_back(text.args);
    };
    if (!object.is_object())
    {
        report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::NotObject));
        return map;
    }
    if (const auto* v = find(object, "midiDevice"))
    {
        if (v->is_string())
            map.midiDevice = v->get<std::string>();
        else
            report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::MidiDevice));
    }
    std::vector<std::uint32_t> foreignIds; // WS-195: ids reservados por las asignaciones desconocidas
    if (const auto* list = find(object, "bindings"))
    {
        if (!list->is_array())
            report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::Bindings));
        else
            for (std::size_t i = 0; i < list->size(); ++i)
            {
                engine_texts::Cause problem;
                Binding binding;
                std::uint32_t foreignId = 0;
                const auto kind = classifyBinding((*list)[i], binding, foreignId, problem);
                if (kind == BindingKind::Invalid)
                {
                    report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::Binding,
                                                               bindingLabel((*list)[i], i), problem));
                    continue;
                }
                const std::uint32_t id = kind == BindingKind::Foreign ? foreignId : binding.id;
                const bool duplicate =
                    std::any_of(map.bindings.begin(), map.bindings.end(),
                                [&](const Binding& b) { return b.id == id; }) ||
                    std::any_of(foreignIds.begin(), foreignIds.end(), [&](std::uint32_t other) { return other == id; });
                if (duplicate)
                {
                    report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::Duplicate,
                                                               bindingLabel((*list)[i], i), {}, bindingIdToString(id)));
                    continue;
                }
                if (kind == BindingKind::Foreign)
                {
                    // WS-195: asignación de una versión posterior: no dispara ni se publica, pero se conserva tal cual.
                    foreignIds.push_back(id);
                    map.foreignBindings.push_back((*list)[i].dump());
                    if (kept)
                        kept->emplace_back(i, "La asignación " + bindingIdToString(id) +
                                                  " es de una versión posterior; no se aplica y se conserva tal cual.");
                    continue;
                }
                map.bindings.push_back(std::move(binding));
            }
    }
    if (const auto* osc = find(object, "osc"))
    {
        std::string problem;
        if (!osc->is_object())
            report(engine_texts::sessionInvalidControl(engine_texts::ControlIssue::OscNotObject));
        else
        {
            if (const auto* v = find(*osc, "enabled"); v && v->is_boolean())
                map.osc.enabled = v->get<bool>();
            if (const auto* v = find(*osc, "outHost"); v && v->is_string())
                map.osc.outHost = v->get<std::string>();
            if (!readPort(*osc, "inPort", 0, map.osc.inPort, problem) ||
                !readPort(*osc, "outPort", 1, map.osc.outPort, problem))
                report(engine_texts::sessionInvalidControl(problem.find("inPort") != std::string::npos
                                                               ? engine_texts::ControlIssue::OscInPort
                                                               : engine_texts::ControlIssue::OscOutPort));
            map.oscUnknown = collectUnknownKeys(*osc, {"enabled", "inPort", "outHost", "outPort"}); // WS-195
        }
    }
    std::uint32_t maxId = 0;
    for (const auto& binding : map.bindings)
        maxId = std::max(maxId, binding.id);
    for (const auto id : foreignIds)
        maxId = std::max(maxId, id); // WS-195: el id de una asignación desconocida no se reutiliza
    map.nextBindingId = maxId + 1;
    if (const auto* v = find(object, "nextBindingId");
        v && v->is_number_integer() && v->get<long long>() >= 1 && v->get<long long>() <= 0x7FFFFFFFLL)
        map.nextBindingId = std::max(map.nextBindingId, v->get<std::uint32_t>());
    map.unknown = collectUnknownKeys(object, {"midiDevice", "bindings", "osc", "nextBindingId"}); // WS-195
    return map;
}
} // namespace backlinedsp
