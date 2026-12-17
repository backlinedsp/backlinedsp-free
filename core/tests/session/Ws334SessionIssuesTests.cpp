// WS-334 (fase 4ab, checkpoint C3): el lector de sesión da forma a sus avisos y a los motivos por los que una sesión no
// abre. Corpus de sesiones dañadas (`Ws334SessionCorpus.h`) que provoca cada fila de S1-S18 y de M1. Para cada
// incidencia comprueba (1) que su `message` es EXACTAMENTE el literal que escribía HEAD (tabla generada desde el
// volcado de antes de C3), (2) que los `args` recomponen ese mismo texto con el catálogo `es` (aviso:
// `engine.notice.<código>`; motivo: `engine.cause.<código>`) y (3) que no pasan de dos niveles de causas contados desde
// el texto (R4). Los textos que salen sin `args` están en una lista cerrada. Va en español: la única prueba de idioma
// de la ronda es la fila `en` de la tabla de casos de `trJson`. Nombres de TEST_CASE en ASCII (ctest/Windows).

#include "Ws334SessionCorpus.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/session/SessionIo.h"
#include "protocol/EngineTexts.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "Ws334SessionIssuesExpected.inc"

namespace et = backlinedsp::engine_texts;
namespace i18n = backlinedsp::i18n;
using backlinedsp::IssueSeverity;
using backlinedsp::SessionParseResult;
using json = nlohmann::json;

namespace
{
const char* severityName(IssueSeverity severity)
{
    return severity == IssueSeverity::Error ? "Error" : severity == IssueSeverity::Warning ? "Warning" : "Info";
}

SessionParseResult parseFixture()
{
    std::ifstream fixture(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws232-problems.backline",
                          std::ios::binary);
    std::ostringstream text;
    text << fixture.rdbuf();
    return backlinedsp::parseSession(text.str());
}

/// Lo que se espera de cada caso, por orden.
std::map<std::string, std::vector<const ExpectedIssue*>> expectedById()
{
    std::map<std::string, std::vector<const ExpectedIssue*>> byId;
    for (const auto& item : expectedIssues())
        byId[item.id].push_back(&item);
    return byId;
}

/// Textos que salen sin `args` a propósito (su motivo, en `4ab-10-sitios.md`): un número que no cabe en un objeto
/// número (|x| >= 1e6) y los casos que el cliente no podría componer.
const std::set<std::string>& noArgsAllowed()
{
    static const std::set<std::string> ids{
        "s1-fader-above-huge",   // 1e30 dB: el texto lleva «+1e+30 dB»
        "s1-fader-invalid",      // -1e39 dB
        "s1-send-invalid",       // -1e39 dB
        "s18-newer-schema-huge", // el esquema no cabe en un `int`
    };
    return ids;
}

void checkIssue(const std::string& caseId, const backlinedsp::SessionIssue& issue)
{
    INFO(caseId << " | " << issue.code << " | " << issue.message);
    if (issue.args.empty())
        return;
    const auto args = json::parse(issue.args, nullptr, false);
    REQUIRE(args.is_object());
    const bool isError = issue.severity == IssueSeverity::Error;
    const auto rebuilt = i18n::trJson((isError ? "engine.cause." : "engine.notice.") + issue.code, issue.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == issue.message);
    CHECK(et::argsDepth(args) <= (isError ? 1 : 2)); // R4: el cliente compone dos niveles desde el texto
}
} // namespace

TEST_CASE("ws334 4ab session reader: every issue keeps its Spanish and its args rebuild it", "[ws334]")
{
    i18n::resetForTests();
    const auto expected = expectedById();
    std::map<std::string, bool> loaded;
    for (const auto& [id, yes] : expectedStates())
        loaded[id] = yes;

    std::size_t withArgs = 0;
    std::size_t withoutArgs = 0;
    for (const auto& item : ws334corpus::corpus())
    {
        INFO("caso " << item.id);
        const auto result = backlinedsp::parseSession(item.text);
        REQUIRE(loaded.count(item.id) == 1);
        CHECK(result.session.has_value() == loaded[item.id]);
        const auto found = expected.find(item.id);
        const std::size_t want = found == expected.end() ? 0 : found->second.size();
        REQUIRE(result.issues.size() == want);
        for (std::size_t i = 0; i < want; ++i)
        {
            const auto& issue = result.issues[i];
            const auto& literal = *found->second[i];
            INFO("incidencia " << i << ": " << issue.code);
            CHECK(std::string(severityName(issue.severity)) == literal.severity);
            CHECK(issue.code == literal.code);
            CHECK(issue.message == literal.message);
            checkIssue(item.id, issue);
            if (issue.args.empty() && issue.severity != IssueSeverity::Info)
            {
                ++withoutArgs;
                CHECK(noArgsAllowed().count(item.id) == 1);
            }
            else if (!issue.args.empty())
                ++withArgs;
        }
    }
    CHECK(withArgs > 100);
    CHECK(withoutArgs == noArgsAllowed().size());

    // La sesión de problemas de WS-232: los mismos literales de siempre y sus args.
    const auto fixture = parseFixture();
    const auto fixtureExpected = expected.find("fixture-ws232");
    REQUIRE(fixtureExpected != expected.end());
    REQUIRE(fixture.issues.size() == fixtureExpected->second.size());
    for (std::size_t i = 0; i < fixture.issues.size(); ++i)
    {
        CHECK(fixture.issues[i].message == fixtureExpected->second[i]->message);
        checkIssue("fixture-ws232", fixture.issues[i]);
    }
}

TEST_CASE("ws334 4ab session reader: the numbers of a gain notice that do not fit have no args", "[ws334]")
{
    i18n::resetForTests();
    const auto where = et::sessionChannelLabel(1, "Voz");
    const auto huge = et::sessionGainAbove(where, et::sessionPartFaderLevel(), 1.0e30, 6.0, 6.0, "");
    CHECK(huge.args.empty());
    CHECK(
        huge.message ==
        "Canal 1 \xC2\xB7 Voz: el nivel del fader guardado (+1e+30 dB) pasa del m\xC3\xA1ximo permitido (+6,0 dB); se "
        "carga en +6,0 dB.");
    const auto normal = et::sessionGainAbove(where, et::sessionPartFaderLevel(), 12.0, 6.0, 6.0, "nd1");
    REQUIRE_FALSE(normal.args.empty());
    const auto args = json::parse(normal.args);
    CHECK(args.at("savedDb").at("sign") == "always");
    CHECK(args.at("savedDb").at("decimals") == 1);
    CHECK(args.at("form") == "aboveNode");
    CHECK(et::argsDepth(args) == 1);
}

TEST_CASE("ws334 4ab session reader: more than three channels in a list give the first three and how many more",
          "[ws334]")
{
    i18n::resetForTests();
    std::vector<et::ChannelAmount> channels{{"Voz", -3.0}, {"Bajo", 2.0}, {"ch3", -0.04}, {"Teclas", 7.5}};
    const auto retired = et::sessionChainOutGainRetired(channels);
    REQUIRE_FALSE(retired.args.empty()); // WS-348: forma `many`, con datos
    const auto args = json::parse(retired.args);
    CHECK(args.at("form") == "many");
    CHECK(args.at("count") == 1);
    CHECK(et::argsDepth(args) <= 2);
    CHECK(retired.message ==
          "Voz (\xE2\x88\x92"
          "3,0 dB), Bajo (+2,0 dB), ch3 (\xE2\x88\x92"
          "0,0 dB) y 1 m\xC3\xA1s: la ganancia de salida de la "
          "cadena ya no existe y no se aplica. Ajusta el fader si hace falta; al guardar la sesi\xC3\xB3n, este aviso "
          "desaparece.");
    const auto rebuiltMany = i18n::trJson("engine.notice.session.chainOutGainRetired", retired.args);
    REQUIRE(rebuiltMany.has_value());
    CHECK(*rebuiltMany == retired.message);
    channels.push_back({"Piano", 1.0});
    channels.push_back({"Coro", 2.0});
    CHECK(json::parse(et::sessionChainOutGainRetired(channels).args).at("count") == 3);
    const auto clamped = et::sessionInputGainClamped(channels, "12");
    REQUIRE_FALSE(clamped.args.empty());
    CHECK(json::parse(clamped.args).at("form") == "many");
    const auto rebuiltClamped = i18n::trJson("engine.notice.session.inputGainClamped", clamped.args);
    REQUIRE(rebuiltClamped.has_value());
    CHECK(*rebuiltClamped == clamped.message);
    CHECK(clamped.message.find(" y 3 m\xC3\xA1s: la ganancia de entrada") != std::string::npos);
    channels.resize(4);
    channels.pop_back();
    const auto three = et::sessionChainOutGainRetired(channels);
    REQUIRE_FALSE(three.args.empty());
    const auto rebuilt = i18n::trJson("engine.notice.session.chainOutGainRetired", three.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == three.message);
}

TEST_CASE("ws348 session reader: the notice of four channels or more composes in English", "[ws348]")
{
    i18n::resetForTests();
    const std::vector<et::ChannelAmount> channels{{"Voz", -3.0}, {"Bajo", 2.0}, {"ch3", -0.04}, {"Teclas", 7.5}};
    const auto retired = et::sessionChainOutGainRetired(channels);
    REQUIRE(i18n::setLanguage("en"));
    const auto english = i18n::trJson("engine.notice.session.chainOutGainRetired", retired.args);
    i18n::resetForTests();
    REQUIRE(english.has_value());
    CHECK(english->find(" and 1 more: chain output gain no longer exists") != std::string::npos);
    CHECK(english->find("Voz") == 0);
}

TEST_CASE("ws334 4ab session reader: the cause of a session that does not open follows the depth guard", "[ws334]")
{
    i18n::resetForTests();
    // Un motivo con piezas dentro (un nivel dentro de la causa) se publica; uno más hondo, no.
    const auto type = et::sessionInvalidType("array", "number");
    const auto cause = et::sessionIssueCause("session.invalidType", type.args);
    REQUIRE(cause.has_value());
    CHECK(et::argsDepth(json{{"reason", *cause}}) == 2);
    const auto rebuilt = i18n::trJson("engine.cause.session.invalidType", type.args);
    REQUIRE(rebuilt.has_value());
    CHECK(*rebuilt == type.message);
    CHECK(type.message == "se esperaba una lista y hay n\xC3\xBAmero");
    json deep{{"a", {{"code", "x"}, {"args", {{"b", {{"code", "y"}}}}}}}};
    CHECK_FALSE(et::sessionIssueCause("session.x", deep.dump()).has_value());
    CHECK_FALSE(et::sessionIssueCause("session.x", "no es json").has_value());
    CHECK(et::causeMessage(et::causeSessionNoReason()) == "error desconocido");
}

TEST_CASE("ws334 4ab session corpus: dump of the reader messages (only with WS334_DUMP_DIR)", "[ws334][snapshot]")
{
    const char* dir = std::getenv("WS334_DUMP_DIR");
    if (dir == nullptr || *dir == 0)
        SKIP("WS334_DUMP_DIR no está definida");
    std::filesystem::create_directories(dir);
    std::ofstream out(std::filesystem::path(dir) / "sesiones.txt", std::ios::binary | std::ios::trunc);
    std::size_t issues = 0;
    for (const auto& item : ws334corpus::corpus())
    {
        const auto result = backlinedsp::parseSession(item.text);
        out << item.id << " | session=" << (result.session.has_value() ? "yes" : "no") << '\n';
        for (const auto& issue : result.issues)
        {
            out << item.id << " | " << severityName(issue.severity) << " | " << issue.code << " | " << issue.message
                << '\n';
            ++issues;
        }
    }
    {
        std::ifstream fixture(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "ws232-problems.backline",
                              std::ios::binary);
        std::ostringstream text;
        text << fixture.rdbuf();
        const auto result = backlinedsp::parseSession(text.str());
        for (const auto& issue : result.issues)
            out << "fixture-ws232 | " << severityName(issue.severity) << " | " << issue.code << " | " << issue.message
                << '\n';
    }
    REQUIRE(out.good());
    CHECK(issues > 100);

    // WS-334 (4c): el mismo corpus compuesto en inglés para el revisor nativo (E2). Sin aserciones sobre el texto: es
    // evidencia, no un test de idioma. Una incidencia sin `args` (los seis casos a propósito) queda en español y se
    // marca.
    REQUIRE(i18n::setLanguage("en"));
    std::ofstream en(std::filesystem::path(dir) / "sesiones-en.txt", std::ios::binary | std::ios::trunc);
    const auto composed = [](const backlinedsp::SessionIssue& issue)
    {
        if (issue.args.empty())
            return issue.message + " [sin args: queda en español]";
        const auto text = i18n::trJson(
            std::string(issue.severity == IssueSeverity::Error ? "engine.cause." : "engine.notice.") + issue.code,
            issue.args);
        return text ? *text : issue.message + " [sin clave en inglés]";
    };
    for (const auto& item : ws334corpus::corpus())
        for (const auto& issue : backlinedsp::parseSession(item.text).issues)
            en << item.id << " | " << severityName(issue.severity) << " | " << issue.code << " | " << composed(issue)
               << '\n';
    for (const auto& issue : parseFixture().issues)
        en << "fixture-ws232 | " << severityName(issue.severity) << " | " << issue.code << " | " << composed(issue)
           << '\n';
    i18n::resetForTests();
    CHECK(en.good());
}
