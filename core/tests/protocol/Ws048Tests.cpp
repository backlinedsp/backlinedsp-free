// WS-048 (a): session.set y el presupuesto de latencia (codec, editor, modo SHOW, estado, archivo de sesión) y los
// campos de latencia de plugins.catalog. Motor real con cliente, sin dispositivos ni ventanas. Nombres en ASCII.

#include "Ws025Support.h"
#include "engine/SessionEditor.h"
#include "engine/ShowMode.h"
#include "plugins/PluginCatalogImpl.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using json = nlohmann::json;

namespace
{
std::string editError(const EditOutcome& outcome)
{
    return outcome.error ? std::string(toString(outcome.error->code)) : std::string{};
}

SessionSet budget(float ms)
{
    SessionSet command;
    command.latencyBudgetMs = ms;
    return command;
}

std::string readAll(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}
} // namespace

TEST_CASE("ws048 codec: session.set parses with and without the field and serializes back", "[ws048][protocol][codec]")
{
    ErrorInfo error;
    const auto parsed = parseClientMessage(R"({"type":"session.set","id":7,"data":{"latencyBudgetMs":5.5}})", error);
    REQUIRE(parsed.has_value());
    const auto* envelope = std::get_if<CommandEnvelope>(&*parsed);
    REQUIRE(envelope != nullptr);
    const auto* set = std::get_if<SessionSet>(&envelope->command);
    REQUIRE(set != nullptr);
    REQUIRE(set->latencyBudgetMs.has_value());
    CHECK(*set->latencyBudgetMs == 5.5f);
    CHECK(commandType(envelope->command) == "session.set");

    const auto empty = parseClientMessage(R"({"type":"session.set","id":8,"data":{}})", error);
    REQUIRE(empty.has_value());
    const auto* emptySet = std::get_if<SessionSet>(&std::get<CommandEnvelope>(*empty).command);
    REQUIRE(emptySet != nullptr);
    CHECK_FALSE(emptySet->latencyBudgetMs.has_value());

    const auto text = serialize(ClientMessage{CommandEnvelope{9, budget(12.0f)}});
    CHECK(json::parse(text).at("data").at("latencyBudgetMs") == 12.0);
    CHECK(serialize(*parseClientMessage(text, error)) == text);

    CHECK_FALSE(
        parseClientMessage(R"({"type":"session.set","id":10,"data":{"latencyBudgetMs":"cinco"}})", error).has_value());
}

TEST_CASE("ws048 editor: session.set stores the budget and validates the range", "[ws048][protocol]")
{
    auto session = routingSession();
    CHECK(session.latencyBudgetMs == 0.0f); // por defecto: sin presupuesto
    SessionEditor editor(session, EditionLimits{});

    REQUIRE(editor.apply(budget(5.0f)).ok());
    CHECK(session.latencyBudgetMs == 5.0f);
    REQUIRE(editor.apply(SessionSet{}).ok()); // sin campos: no cambia nada
    CHECK(session.latencyBudgetMs == 5.0f);
    REQUIRE(editor.apply(budget(0.0f)).ok()); // 0 quita el presupuesto
    CHECK(session.latencyBudgetMs == 0.0f);
    REQUIRE(editor.apply(budget(1000.0f)).ok());

    for (const float bad :
         {-1.0f, 1000.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()})
    {
        session.latencyBudgetMs = 3.0f;
        CHECK(editError(editor.apply(budget(bad))) == "protocol.badMessage");
        CHECK(session.latencyBudgetMs == 3.0f); // un valor rechazado no toca el anterior
    }
}

TEST_CASE("ws048 show: session.set is locked in SHOW mode in the policy and in the engine", "[ws048][protocol][engine]")
{
    CHECK(isLockedByShowMode(budget(5.0f)));

    TestEngine e(routingSession());
    REQUIRE(e.call(ShowSet{true}).ok);
    CHECK(errorCodeOf(e.call(budget(5.0f))) == "show.locked");
    CHECK(e.state().at("session").at("latencyBudgetMs") == 0.0);
    REQUIRE(e.call(ShowSet{false}).ok);
    CHECK(e.call(budget(5.0f)).ok);
}

TEST_CASE("ws048 engine: the budget shows up in state.full, marks the session dirty and is saved", "[ws048][engine]")
{
    TestEngine e(routingSession());
    const auto initial = json::parse(e.client.lastStateFull()->state);
    CHECK(initial.at("session").at("latencyBudgetMs") == 0.0);
    CHECK(initial.at("session").at("dirty") == false);

    REQUIRE(e.call(budget(4.5f)).ok);
    const auto state = e.state();
    CHECK(state.at("session").at("latencyBudgetMs") == 4.5);
    CHECK(state.at("session").at("dirty") == true);

    CHECK(errorCodeOf(e.call(budget(-2.0f))) == "protocol.badMessage");
    CHECK(e.state().at("session").at("latencyBudgetMs") == 4.5);

    const auto file = e.dataDir.path / "con-presupuesto.wstage";
    REQUIRE(e.call(SessionSave{file.generic_string()}).ok);
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(loaded.session->latencyBudgetMs == 4.5f);
}

TEST_CASE("ws048 session file: the budget round-trips and is left out when it is zero", "[ws048][session]")
{
    const auto directory = std::filesystem::temp_directory_path() / "ws048-session";
    std::filesystem::create_directories(directory);
    const auto file = directory / "presupuesto.wstage";

    auto session = routingSession();
    REQUIRE(saveSessionFile(file, session, false).ok);
    CHECK_FALSE(json::parse(readAll(file)).contains("latencyBudgetMs")); // una sesion anterior se escribe igual

    session.latencyBudgetMs = 2.5f;
    REQUIRE(saveSessionFile(file, session, false).ok);
    CHECK(json::parse(readAll(file)).at("latencyBudgetMs") == 2.5);
    const auto loaded = loadSessionFile(file);
    REQUIRE(loaded.session.has_value());
    CHECK(loaded.session->latencyBudgetMs == 2.5f);
    CHECK(loaded.session->unknown.empty()); // la clave es conocida: no se guarda como desconocida

    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
}

TEST_CASE("ws048 session file: an invalid budget is ignored with a warning", "[ws048][session]")
{
    const auto directory = std::filesystem::temp_directory_path() / "ws048-session-bad";
    std::filesystem::create_directories(directory);
    const auto file = directory / "mala.wstage";
    REQUIRE(saveSessionFile(file, routingSession(), false).ok);

    for (const json& bad : {json("cinco"), json(-3.0), json(5000.0)})
    {
        auto document = json::parse(readAll(file));
        document["latencyBudgetMs"] = bad;
        std::ofstream(file, std::ios::binary | std::ios::trunc) << document.dump(2);
        const auto loaded = loadSessionFile(file);
        REQUIRE(loaded.session.has_value());
        CHECK(loaded.session->latencyBudgetMs == 0.0f);
        bool warned = false;
        for (const auto& issue : loaded.issues)
            warned = warned || issue.code == "session.badLatencyBudget";
        CHECK(warned);
    }

    std::error_code ec;
    std::filesystem::remove_all(directory, ec);
}

TEST_CASE("ws048 catalog: plugins.catalog publishes the latency fields of every plugin", "[ws048][engine][catalog]")
{
    TestEngine e(routingSession(), {},
                 [](const std::filesystem::path& dataDir)
                 {
                     std::filesystem::create_directories(dataDir / "plugins");
                     scan_detail::CatalogImpl catalog(dataDir / "plugins");
                     PluginDescription measured;
                     measured.ref = {PluginFormatId::Clap, "ws.measured", "Medido", "BacklineDSP", "1", "$CLAP/a.clap"};
                     measured.latencySamples48k = 192;
                     measured.latencyVariesWithBuffer = true;
                     PluginDescription unknown;
                     unknown.ref = {PluginFormatId::Clap, "ws.unknown", "Sin medir",
                                    "BacklineDSP",        "1",          "$CLAP/b.clap"};
                     catalog.store(dataDir / "a.clap", {1, 2, true}, {measured});
                     catalog.store(dataDir / "b.clap", {1, 2, true}, {unknown});
                     REQUIRE(catalog.save());
                 });
    const auto result = e.call(PluginsCatalog{});
    REQUIRE(result.ok);
    const auto plugins = json::parse(result.data).at("plugins");
    REQUIRE(plugins.size() == 2);
    for (const auto& plugin : plugins)
    {
        REQUIRE(plugin.at("latencySamples48k").is_number_integer());
        REQUIRE(plugin.at("latencyVariesWithBuffer").is_boolean());
        if (plugin.at("uid") == "ws.measured")
        {
            CHECK(plugin.at("latencySamples48k") == 192);
            CHECK(plugin.at("latencyVariesWithBuffer") == true);
        }
        else
        {
            CHECK(plugin.at("latencySamples48k") == -1);
            CHECK(plugin.at("latencyVariesWithBuffer") == false);
        }
    }
}
