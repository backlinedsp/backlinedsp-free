// Tests de WS-229 (b): la ganancia de entrada pasa de -24..+24 a -24..+12 dB. Una sesion guardada con mas de +12 se
// carga en +12 con UN aviso `session.inputGainClamped` que nombra los canales (estilo `session.chainOutGainRetired`);
// al guardar queda +12 y el aviso desaparece; una sesion dentro del rango se reescribe como siempre. Nombres de
// TEST_CASE en ASCII.

#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;
using namespace backlinedsp;

namespace
{
using json = nlohmann::ordered_json;

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

/// La sesion con todo lo conocido de WS-195 (a): Voz (ch1, -3.5 de entrada), Guitarra, Bus FX y Grupo.
json baseDoc()
{
    return json::parse(readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline"));
}

int count(const SessionParseResult& result, std::string_view code)
{
    int n = 0;
    for (const auto& issue : result.issues)
        if (issue.code == code)
            ++n;
    return n;
}

const SessionIssue* find(const SessionParseResult& result, std::string_view code)
{
    for (const auto& issue : result.issues)
        if (issue.code == code)
            return &issue;
    return nullptr;
}
} // namespace

TEST_CASE("ws229b a session with +18 and +24 loads at +12 with one warning naming the channels",
          "[ws229][ws229b][session]")
{
    auto doc = baseDoc();
    doc["channels"][0]["inputGainDb"] = 18.0; // Voz
    doc["channels"][1]["inputGainDb"] = 24.0; // Guitarra
    doc["channels"][2]["inputGainDb"] = 6.0;  // Bus FX: dentro del rango
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    const auto& channels = parsed.session->channels;
    CHECK(channels[0].inputGainDb == 12.0f);
    CHECK(channels[1].inputGainDb == 12.0f);
    CHECK(channels[2].inputGainDb == 6.0f);

    // UN aviso (no uno por canal), con los dos canales y sus valores guardados; ningun gainOutOfRange.
    REQUIRE(count(parsed, "session.inputGainClamped") == 1);
    CHECK(count(parsed, "session.gainOutOfRange") == 0);
    CHECK(parsed.issues.size() == 1);
    const auto* issue = find(parsed, "session.inputGainClamped");
    CHECK(issue->severity == IssueSeverity::Warning);
    CHECK(issue->pointer == "/channels");
    CHECK(issue->message.find("Voz (+18,0 dB)") != std::string::npos);
    CHECK(issue->message.find("Guitarra (+24,0 dB)") != std::string::npos);
    CHECK(issue->message.find("Bus FX") == std::string::npos);
    CHECK(issue->message.find("+12 dB") != std::string::npos);

    // Al guardar queda +12 y el aviso desaparece al volver a cargar.
    const auto saved = json::parse(serializeSession(*parsed.session));
    CHECK(saved["channels"][0]["inputGainDb"] == 12.0);
    CHECK(saved["channels"][1]["inputGainDb"] == 12.0);
    CHECK(saved["channels"][2]["inputGainDb"] == 6.0);
    const auto again = parseSession(serializeSession(*parsed.session));
    REQUIRE(again.session.has_value());
    CHECK(again.issues.empty());
}

TEST_CASE("ws229b one clamped channel is named with its own pointer", "[ws229][ws229b][session]")
{
    auto doc = baseDoc();
    doc["channels"][1]["inputGainDb"] = 12.5;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->channels[1].inputGainDb == 12.0f);
    const auto* issue = find(parsed, "session.inputGainClamped");
    REQUIRE(issue != nullptr);
    CHECK(issue->pointer == "/channels/1/inputGainDb");
    CHECK(issue->message.find("Guitarra (+12,5 dB)") != std::string::npos);
}

TEST_CASE("ws229b the top of the range and anything inside it load without warning", "[ws229][ws229b][session]")
{
    auto doc = baseDoc();
    doc["channels"][0]["inputGainDb"] = 12.0;
    doc["channels"][1]["inputGainDb"] = -24.0;
    doc["channels"][2]["inputGainDb"] = 11.9;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.issues.empty());
    CHECK(parsed.session->channels[0].inputGainDb == 12.0f);
    CHECK(parsed.session->channels[1].inputGainDb == -24.0f);
}

TEST_CASE("ws229b below the minimum keeps the old per value warning", "[ws229][ws229b][session]")
{
    auto doc = baseDoc();
    doc["channels"][0]["inputGainDb"] = -30.0;
    doc["channels"][1]["inputGainDb"] = 30.0;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.session->channels[0].inputGainDb == -24.0f);
    CHECK(parsed.session->channels[1].inputGainDb == 12.0f);
    CHECK(count(parsed, "session.gainOutOfRange") == 1);
    CHECK(count(parsed, "session.inputGainClamped") == 1);
}

TEST_CASE("ws229b a session inside the range is rewritten as before", "[ws229][ws229b][session]")
{
    // El golden de WS-195 (a) lo guardo el motor de la beta.20 con -3.5 de entrada: sin avisos y byte a byte.
    const auto golden = readAll(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws195-golden-known.backline");
    const auto parsed = parseSession(golden);
    REQUIRE(parsed.session.has_value());
    CHECK(parsed.issues.empty());
    CHECK(serializeSession(*parsed.session) == golden);
}

TEST_CASE("ws229b a cue does not store the input gain: an inputGainDb in a cue is just an unknown key",
          "[ws229][ws229b][session]")
{
    // WS-211 (P1): la ganancia de entrada no va en los snapshots. Una clave `inputGainDb` en un cue (de una version
    // futura) se conserva tal cual (WS-192), no se recorta y no avisa.
    auto doc = baseDoc();
    doc["snapshots"][0]["channels"]["ch1"]["inputGainDb"] = 18.0;
    const auto parsed = parseSession(doc.dump());
    REQUIRE(parsed.session.has_value());
    CHECK(count(parsed, "session.inputGainClamped") == 0);
    CHECK(json::parse(serializeSession(*parsed.session))["snapshots"][0]["channels"]["ch1"]["inputGainDb"] == 18.0);
}
