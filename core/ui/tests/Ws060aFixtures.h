#pragma once

// WS-060 (a): la fixture `fixtures/ws060a-state-full.json` (un `state.full` real del motor con audio simulado; se
// regenera con el caso oculto [ws060a-dump] de Ws060aProtocolTests.cpp) y su variante con latencia distinta de cero.
// Solo ASCII.

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>
#include <string>

namespace backlinedsp::ws060a
{
using json = nlohmann::json;

inline json fixture()
{
    std::ifstream file(std::string(BACKLINEDSP_UI_FIXTURES_DIR) + "/ws060a-state-full.json");
    REQUIRE(file.good());
    std::stringstream text;
    text << file.rdbuf();
    return json::parse(text.str());
}

/// Copia del documento real con un plugin de 64 muestras en ch1 y el PDC que el motor pondria en ch2 (comparte la
/// salida 1): ch2 recibe un retardo de 64 entre su trim y su salida.
inline json withLatency(json doc)
{
    doc["plugins"]["pl1"]["latencySamples"] = 64;
    doc["plugins"]["pl1"]["instance"] = "ready";
    doc["plugins"]["pl2"]["instance"] = "ready";
    doc["channels"]["ch1"]["latencySamples"] = 64;
    doc["channels"]["ch1"]["compensationSamples"] = 0;
    doc["channels"]["ch2"]["out"] = json::array({1});
    doc["channels"]["ch2"]["latencySamples"] = 64;
    doc["channels"]["ch2"]["compensationSamples"] = 64;
    auto& nodes = doc["latency"]["nodes"];
    nodes["pl1"] = {{"in", 0}, {"out", 64}};
    nodes["pl2"] = {{"in", 64}, {"out", 64}};
    for (const char* key : {"ch1.pre", "ch1.trim", "ch1.out"})
        nodes[key] = {{"in", 64}, {"out", 64}};
    nodes["ch2.out"] = {{"in", 64}, {"out", 64}};
    doc["latency"]["maxOutputSamples"] = 64;
    doc["latency"]["generation"] = 3;
    doc["latency"]["delays"] = json::array({{{"from", "ch2.trim"}, {"to", "ch2.out"}, {"samples", 64}}});
    return doc;
}

} // namespace backlinedsp::ws060a
