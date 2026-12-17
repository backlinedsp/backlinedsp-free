// WS-334 (fase 4ab, C3): corpus de sesiones dañadas. Cada caso provoca uno o varios avisos del lector de sesión
// (S1-S18) o un motivo por el que no abre (M1). Lo comparten el volcado de mensajes (`WS334_DUMP_DIR`) y el test de
// comportamiento. Los JSON van escritos a mano (no con el escritor de sesiones) para poder romperlos.
#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace ws334corpus
{
using json = nlohmann::json;

struct Case
{
    std::string id;
    std::string text;
};

inline json chan(const std::string& id, const std::string& name = "", json extra = json::object())
{
    json c{{"id", id}, {"name", name}, {"in", json::array({1})}, {"out", json::array({1, 2})}};
    for (auto& [k, v] : extra.items())
        c[k] = v;
    return c;
}

inline json bus(const std::string& id, const std::string& name = "", json extra = json::object())
{
    json c{{"id", id}, {"name", name}, {"kind", "bus"}, {"busWidth", 2}, {"out", json::array({3, 4})}};
    for (auto& [k, v] : extra.items())
        c[k] = v;
    return c;
}

inline json plug(const std::string& id, const std::string& label = "", json extra = json::object())
{
    json p{{"id", id},
           {"label", label},
           {"ref", {{"format", "VST3"}, {"uid", "0F1E2D3C4B5A69788796A5B4C3D2E1F0"}, {"name", ""}}}};
    for (auto& [k, v] : extra.items())
        p[k] = v;
    return p;
}

inline json sess(json channels = json::array(), json plugins = json::array(), json extra = json::object())
{
    json s{{"format", "backlinedsp.session"},
           {"schemaVersion", 1},
           {"channels", std::move(channels)},
           {"plugins", std::move(plugins)}};
    for (auto& [k, v] : extra.items())
        s[k] = v;
    return s;
}

inline json arr(std::initializer_list<json> items)
{
    json list = json::array();
    for (const auto& item : items)
        list.push_back(item);
    return list;
}

inline std::vector<Case> corpus()
{
    std::vector<Case> c;
    const auto add = [&](std::string id, const json& s) { c.push_back({std::move(id), s.dump()}); };
    const auto text = [&](std::string id, std::string t) { c.push_back({std::move(id), std::move(t)}); };
    const json none = json::object();

    // --- M1: la sesión no abre
    text("m1-json-syntax", "{ \"format\": ");
    text("m1-json-root", "[1, 2]");
    text("m1-not-a-session", R"({"format": "otra.cosa"})");
    text("m1-schema-missing", R"({"format": "backlinedsp.session"})");
    text("m1-schema-below-one", R"({"format": "backlinedsp.session", "schemaVersion": 0})");
    add("m1-type-array-number", sess(5));
    add("m1-type-object-string", sess(arr({}), arr({}), {{"audio", "x"}}));
    add("m1-type-string-null", sess(arr({json{{"id", "ch1"}, {"name", nullptr}}})));
    add("m1-type-boolean-array", sess(arr({chan("ch1", "", {{"mute", json::array()}})})));
    add("m1-type-number-object", sess(arr({}), arr({}), {{"audio", {{"sampleRate", json::object()}}}}));
    add("m1-type-integer-boolean", sess(arr({}), arr({}), {{"audio", {{"bufferSize", true}}}}));
    add("m1-type-integer-string", sess(arr({chan("ch1", "", {{"in", arr({"x"})}})})));
    add("m1-missing-field", sess(arr({json{{"name", "x"}}})));
    add("m1-out-of-range-integer", sess(arr({}), arr({}), {{"audio", {{"bufferSize", 4000000000LL}}}}));
    add("m1-out-of-range-counter", sess(arr({}), arr({}), {{"nextId", {{"ch", 0}}}}));
    add("m1-out-of-range-ports", sess(arr({chan("ch1", "", {{"in", arr({0})}})})));
    add("m1-out-of-range-sidechain", sess(arr({}), arr({plug("pl1", "", {{"sidechainChannels", 3}})})));
    add("m1-out-of-range-midi-channel",
        sess(arr({}), arr({}),
             {{"snapshots", arr({json{{"id", "sn1"}, {"trigger", {{"midi", {{"channel", 17}, {"program", 0}}}}}}})}}));
    add("m1-out-of-range-midi-program",
        sess(arr({}), arr({}),
             {{"snapshots", arr({json{{"id", "sn1"}, {"trigger", {{"midi", {{"channel", 1}, {"program", 128}}}}}}})}}));
    add("m1-invalid-id-channel", sess(arr({chan("x1")})));
    add("m1-invalid-id-plugin", sess(arr({}), arr({plug("q")})));
    add("m1-invalid-id-snapshot", sess(arr({}), arr({}), {{"snapshots", arr({json{{"id", "zz"}}})}}));
    add("m1-invalid-id-active", sess(arr({}), arr({}), {{"activeSnapshot", "zz"}}));
    add("m1-invalid-id-chain", sess(arr({chan("ch1", "", {{"chain", arr({"zz"})}})})));
    add("m1-invalid-id-plugin-param",
        sess(arr({}), arr({plug("pl1", "", {{"params", arr({json{{"id", "zz"}, {"value", 0.5}}})}})})));
    add("m1-invalid-id-snapshot-channel",
        sess(arr({}), arr({}), {{"snapshots", arr({json{{"id", "sn1"}, {"channels", {{"zz", none}}}}})}}));
    add("m1-invalid-id-snapshot-plugin",
        sess(arr({}), arr({}), {{"snapshots", arr({json{{"id", "sn1"}, {"plugins", {{"zz", none}}}}})}}));
    add("m1-invalid-id-snapshot-param",
        sess(arr({}), arr({}),
             {{"snapshots", arr({json{{"id", "sn1"}, {"plugins", {{"pl1", {{"params", {{"zz", 0.5}}}}}}}}})}}));
    add("m1-invalid-id-snapshot-send",
        sess(arr({}), arr({}), {{"snapshots", arr({json{{"id", "sn1"}, {"sends", {{"zz", none}}}}})}}));
    add("m1-unknown-format-in-channel",
        sess(arr({chan("ch1", "Voz", {{"chain", arr({"pl1"})}})}),
             arr({json{{"id", "pl1"}, {"label", "Gate"}, {"ref", {{"format", "xyz"}, {"uid", "u"}}}}})));
    add("m1-unknown-format-alone",
        sess(arr({}), arr({json{{"id", "pl1"}, {"ref", {{"format", "xyz"}, {"uid", "u"}}}}})));
    add("m1-duplicate-id", sess(arr({chan("ch1"), chan("ch1")})));

    // --- S18: esquema más nuevo (el de 3000000000 no cabe en un `int`: sale sin `args`)
    add("s18-newer-schema", sess(arr({}), arr({}), {{"schemaVersion", 99}}));
    add("s18-newer-schema-huge", sess(arr({}), arr({}), {{"schemaVersion", 3000000000LL}}));

    // --- S1, S2: ganancias fuera de rango
    add("s1-fader-above", sess(arr({chan("ch1", "Voz", {{"gainDb", 12}})})));
    add("s1-fader-above-huge", sess(arr({chan("ch1", "", {{"gainDb", 1e30}})})));
    add("s1-fader-invalid", sess(arr({chan("ch1", "Voz", {{"gainDb", -1e39}})})));
    add("s1-send-above",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"gainDb", 12}}})}}),
                  bus("ch2", "Reverb")})));
    add("s1-send-invalid",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"gainDb", -1e39}}})}}),
                  bus("ch2", "Reverb")})));
    add("s1-cue-channel-above",
        sess(arr({chan("ch1", "Voz")}), arr({}),
             {{"snapshots", arr({json{{"id", "sn1"},
                                      {"name", "Canción"},
                                      {"channels", {{"ch1", {{"gainDb", 12}}}, {"ch7", {{"gainDb", 12}}}}}}})}}));
    add("s1-cue-send-above",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}}})}}), bus("ch2", "Reverb")}),
             arr({}), {{"snapshots", arr({json{{"id", "sn1"}, {"sends", {{"nd1", {{"gainDb", 12}}}}}}})}}));
    add("s2-input-range", sess(arr({chan("ch1", "Voz", {{"inputGainDb", -30}})})));

    // --- S3, S4: avisos únicos con la lista de canales
    for (int n = 1; n <= 4; ++n)
    {
        json chOut = json::array();
        json chIn = json::array();
        const char* names[] = {"Voz", "Bajo", "", "Teclas"};
        const double amounts[] = {-3.0, 2.0, -0.04, 7.5};
        for (int i = 0; i < n; ++i)
        {
            const std::string id = "ch" + std::to_string(i + 1);
            chOut.push_back(chan(id, names[i], {{"chainOutGainDb", amounts[i]}}));
            chIn.push_back(chan(id, names[i], {{"inputGainDb", 18 + i}}));
        }
        add("s3-chain-out-gain-" + std::to_string(n), sess(chOut));
        add("s4-input-gain-clamped-" + std::to_string(n), sess(chIn));
    }

    // --- S5, S6: canales y salida a bus
    add("s5-unknown-kind", sess(arr({chan("ch1", "Voz", {{"kind", "weird"}})})));
    add("s5-bus-width", sess(arr({bus("ch1", "Bus", {{"busWidth", 3}})})));
    add("s5-bus-input", sess(arr({bus("ch1", "Bus", {{"in", arr({5})}})})));
    add("s5-bus-role-group-on-channel", sess(arr({chan("ch1", "Voz", {{"busRole", "group"}})})));
    add("s5-unknown-bus-role", sess(arr({bus("ch1", "Bus", {{"busRole", "monitor"}})})));
    add("s5-unknown-bus-role-number", sess(arr({bus("ch1", "Bus", {{"busRole", 7}})})));
    add("s6-out-bus-invalid", sess(arr({chan("ch1", "Voz", {{"outBus", 5}})})));
    add("s6-sends-list", sess(arr({chan("ch1", "Voz", {{"sends", 5}})})));
    add("s6-nodes-list", sess(arr({chan("ch1", "Voz", {{"nodes", 5}})})));
    add("s6-routing-list", sess(arr({chan("ch1", "Voz", {{"routing", 5}})})));
    add("s6-send-tap-invalid",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"from", 5}}})}}),
                  bus("ch2", "Reverb")})));

    // --- S7: un elemento de ruteo ilegible
    add("s7-send-missing-to", sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}}})}})})));
    add("s7-send-element", sess(arr({chan("ch1", "Voz", {{"sends", arr({5})}})})));
    add("s7-send-field-type",
        sess(arr(
            {chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"pre", "x"}}})}}), bus("ch2")})));
    add("s7-send-invalid-id",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "zz"}, {"to", "ch2"}}})}}), bus("ch2")})));
    add("s7-node-field-type", sess(arr({chan("ch1", "Voz", {{"nodes", arr({json{{"id", "nd1"}, {"kind", 5}}})}})})));
    add("s7-node-element", sess(arr({chan("ch1", "Voz", {{"nodes", arr({"x"})}})})));
    add("s7-connection-field-type",
        sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"from", 5}, {"to", "pre"}}})}})})));
    add("s7-connection-missing-from", sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"to", "pre"}}})}})})));
    add("s7-connection-invalid-endpoint", sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"from", "zz"}}})}})})));
    add("s7-connection-port-type",
        sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"from", "in"}, {"to", "pre"}, {"port", 5}}})}})})));

    // --- S8: ids repetidos
    add("s8-duplicate-sends",
        sess(arr({chan("ch1", "Voz",
                       {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}}, json{{"id", "nd1"}, {"to", "ch2"}}})}}),
                  bus("ch2")})));
    add("s8-duplicate-nodes",
        sess(arr(
            {chan("ch1", "Voz",
                  {{"nodes", arr({json{{"id", "nd1"}, {"kind", "sum"}}, json{{"id", "nd1"}, {"kind", "sum"}}})}})})));

    // --- S9, S10, S11, S12: referencias y ciclos
    add("s9-out-bus-self", sess(arr({bus("ch1", "Bus", {{"outBus", "ch1"}})})));
    add("s9-out-bus-missing", sess(arr({chan("ch1", "Voz", {{"outBus", "ch9"}})})));
    add("s9-out-bus-not-bus", sess(arr({chan("ch1", "Voz", {{"outBus", "ch2"}}), chan("ch2", "Guitarra")})));
    add("s9-send-tap-other-input",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch3"}, {"from", "ch2.in"}}})}}),
                  chan("ch2", "Guitarra"), bus("ch3")})));
    add("s9-send-tap-plugin-outside-chain",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"from", "pl1"}}})}}),
                  bus("ch2")}),
             arr({plug("pl1", "Gate")})));
    add("s9-send-tap-plugin-missing",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"from", "pl9"}}})}}),
                  bus("ch2")})));
    add("s9-send-tap-node",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}, {"from", "nd5"}}})}}),
                  bus("ch2")})));
    add("s9-send-key-missing",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "pl9:sidechain"}}})}})})));
    add("s9-send-bus-missing", sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch9"}}})}})})));
    add("s9-send-not-bus", sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "ch2"}}})}}),
                                     chan("ch2", "Guitarra")})));
    add("s9-connection-plugin-missing",
        sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"from", "in"}, {"to", "pl9"}}})}})})));
    add("s9-connection-channel-missing",
        sess(arr({chan("ch1", "Voz",
                       {{"nodes", arr({json{{"id", "nd1"}, {"kind", "sum"}}})},
                        {"routing", arr({json{{"from", "ch9.in"}, {"to", "nd1"}}})}})})));
    add("s9-connection-node-unknown",
        sess(arr({chan("ch1", "Voz", {{"routing", arr({json{{"from", "in"}, {"to", "nd5"}}})}})})));
    add("s9-chain-hole", sess(arr({chan("ch1", "Voz", {{"chain", arr({"pl9"})}})})));
    add("s9-cue-send-level",
        sess(arr({}), arr({}),
             {{"snapshots", arr({json{{"id", "sn1"}, {"name", "Canción"}, {"sends", {{"nd7", {{"gainDb", 0}}}}}}})}}));
    add("s10-send-no-key-port",
        sess(arr({chan("ch1", "Voz", {{"sends", arr({json{{"id", "nd1"}, {"to", "pl1:sidechain"}}})}})}),
             arr({plug("pl1", "Gate", {{"sidechainChannels", 0}})})));
    add("s10-connection-not-plugin",
        sess(arr(
            {chan("ch1", "Voz", {{"routing", arr({json{{"from", "in"}, {"to", "pre"}, {"port", "sidechain"}}})}})})));
    add("s10-connection-no-key-port",
        sess(arr({chan("ch1", "Voz",
                       {{"chain", arr({"pl1"})},
                        {"routing", arr({json{{"from", "in"}, {"to", "pl1"}, {"port", "sidechain"}}})}})}),
             arr({plug("pl1", "", {{"sidechainChannels", 0}})})));
    add("s11-invalid-connection", sess(arr({chan("ch1", "Voz",
                                                 {{"chain", arr({"pl1"})},
                                                  {"routing", arr({json{{"from", "pre"}, {"to", "in"}},
                                                                   json{{"from", "pl1"}, {"to", "ch2.in"}}})}}),
                                            chan("ch2", "Bajo")}),
                                       arr({plug("pl1", "Gate")})));
    add("s12-cycle-out-bus", sess(arr({bus("ch1", "A", {{"outBus", "ch2"}}), bus("ch2", "B", {{"outBus", "ch1"}})})));
    add("s12-cycle-send-tap", sess(arr({bus("ch1", "Reverb",
                                            {{"chain", arr({"pl1"})},
                                             {"sends", arr({json{{"id", "nd1"}, {"to", "ch1"}, {"from", "pl1"}}})}})}),
                                   arr({plug("pl1", "Verb")})));

    // --- S13, S14, S15: plugins, cues y ajustes
    add("s13-state-encoding",
        sess(arr({chan("ch1", "Voz", {{"chain", arr({"pl1"})}})}),
             arr({plug("pl1", "EQ", {{"state", {{"codec", "x"}, {"sha256", "00"}, {"base64", "!!!"}}}})})));
    add("s13-state-hash",
        sess(arr({}), arr({plug("pl1", "", {{"state", {{"codec", "x"}, {"sha256", "00"}, {"base64", "AAAA"}}}})})));
    add("s14-cue-scope-color-trigger",
        sess(arr({}), arr({}),
             {{"snapshots",
               arr({json{{"id", "sn1"},
                         {"name", "Canción"},
                         {"scope", "rack:ch1"},
                         {"color", "rojo"},
                         {"trigger", {{"midi", {{"type", "controlChange"}, {"channel", 1}, {"controller", 7}}}}}},
                    json{{"id", "sn2"}, {"scope", ""}, {"color", "#12"}}})}}));
    add("s15-nd-above-next", sess(arr({chan("ch1", "Voz", {{"nodes", arr({json{{"id", "nd5"}, {"kind", "sum"}}})}})}),
                                  arr({}), {{"nextId", {{"nd", 2}}}}));
    add("s15-latency-budget", sess(arr({}), arr({}), {{"latencyBudgetMs", 5000}}));
    add("s15-listen", sess(arr({}), arr({}), {{"listen", {{"outputs", arr({0})}}}}));

    // --- S16: control externo
    add("s16-control-not-object", sess(arr({}), arr({}), {{"control", 5}}));
    add("s16-control-midi-device", sess(arr({}), arr({}), {{"control", {{"midiDevice", 5}}}}));
    add("s16-control-bindings-list", sess(arr({}), arr({}), {{"control", {{"bindings", 5}}}}));
    add("s16-control-bindings",
        sess(
            arr({}), arr({}),
            {{"control",
              {{"bindings",
                arr({5, json{{"source", "cc:1:1"}, {"action", {{"kind", "panic"}}}},
                     json{{"id", "xx"}, {"source", "cc:1:1"}}, json{{"id", "bd1"}},
                     json{{"id", "bd2"}, {"source", "cc:1:2"}},
                     json{{"id", "bd3"}, {"source", "cc:1:3"}, {"action", 5}},
                     json{{"id", "bd4"}, {"source", "cc:1:4"}, {"action", json::object()}},
                     json{{"id", "bd5"},
                          {"source", "pc:1:5"},
                          {"action", {{"kind", "recallSnapshot"}, {"snapshot", "zz"}}}},
                     json{{"id", "bd6"}, {"source", "note:1:6"}, {"action", {{"kind", "stepSnapshot"}, {"step", 5}}}},
                     json{{"id", "bd7"}, {"source", "cc:*:7"}, {"action", {{"kind", "setParam"}, {"param", "1"}}}},
                     json{{"id", "bd8"}, {"source", "note:1:8"}, {"action", {{"kind", "setBypass"}, {"node", "zz"}}}},
                     json{{"id", "bd9"}, {"source", "note:1:9"}, {"action", {{"kind", "setMute"}, {"channel", "zz"}}}},
                     json{{"id", "bd10"}, {"source", "pc:17:5"}, {"action", {{"kind", "panic"}}}},
                     json{
                         {"id", "bd11"}, {"source", "cc:1:11:b5"}, {"action", {{"kind", "setBypass"}, {"node", "zz"}}}},
                     json{
                         {"id", "bd12"}, {"source", "cc:*:12:b5"}, {"action", {{"kind", "setBypass"}, {"node", "zz"}}}},
                     json{{"id", "bd13"}, {"source", "cc:1:13"}, {"action", {{"kind", "panic"}}}},
                     json{{"id", "bd13"}, {"source", "cc:1:14"}, {"action", {{"kind", "panic"}}}}})}}}}));
    add("s16-control-osc",
        sess(arr({}), arr({}), {{"control", {{"osc", {{"enabled", true}, {"inPort", 70000}, {"outPort", 0}}}}}}));
    add("s16-control-osc-out-port",
        sess(arr({}), arr({}), {{"control", {{"osc", {{"enabled", true}, {"outPort", 0}}}}}}));
    add("s16-control-osc-not-object", sess(arr({}), arr({}), {{"control", {{"osc", 5}}}}));
    add("s16-control-in-port-only", sess(arr({}), arr({}), {{"control", {{"osc", {{"inPort", -1}}}}}}));

    // --- S17: datos de otra versión
    add("s17-foreign-other", sess(arr({}), arr({}), {{"futuro", 1}}));
    add("s17-foreign-control-and-other",
        sess(arr({}), arr({}),
             {{"futuro", 1},
              {"control",
               {{"bindings", arr({json{{"id", "bd1"}, {"source", "cc:1:1"}, {"action", {{"kind", "futuro"}}}},
                                  json{{"id", "bd2"}, {"source", "cc:1:2"}, {"action", {{"kind", "futuro"}}}}})}}}}));
    add("s17-foreign-control-and-routing",
        sess(arr({chan("ch1", "Voz", {{"nodes", arr({json{{"id", "nd1"}, {"kind", "mezcla"}}})}})}), arr({}),
             {{"control",
               {{"bindings", arr({json{{"id", "bd1"}, {"source", "cc:1:1"}, {"action", {{"kind", "futuro"}}}},
                                  json{{"id", "bd2"}, {"source", "cc:1:2"}, {"action", {{"kind", "futuro"}}}}})}}}}));
    add("s17-foreign-routing", sess(arr({chan("ch1", "Voz",
                                              {{"nodes", arr({json{{"id", "nd1"}, {"kind", "mezcla"}}})},
                                               {"sends", arr({json{{"id", "nd2"}, {"to", "canal-9"}}})}})}),
                                    arr({}), {}));
    add("s17-foreign-all-three",
        sess(arr({chan("ch1", "Voz", {{"nodes", arr({json{{"id", "nd1"}, {"kind", "mezcla"}}})}})}), arr({}),
             {{"futuro", 1},
              {"control",
               {{"bindings", arr({json{{"id", "bd1"}, {"source", "cc:1:1"}, {"action", {{"kind", "futuro"}}}}})}}}}));
    add("s17-foreign-three-routing-pieces",
        sess(arr({chan("ch1", "Voz",
                       {{"nodes", arr({json{{"id", "nd1"}, {"kind", "mezcla"}}, json{{"id", "nd2"}, {"kind", "otro"}},
                                       json{{"id", "nd3"}, {"kind", "mas"}}})}})})));
    return c;
}
} // namespace ws334corpus
