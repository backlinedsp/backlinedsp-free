// WS-048 (b): proyección del catálogo con latencia (plugins.catalog) y del presupuesto de latencia de la sesión
// (state.session.latencyBudgetMs), sin red ni motor. ASCII en los nombres de los casos (ctest/Windows).

#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using json = nlohmann::json;

namespace
{
json documentWithSession(const json& session)
{
    return json{{"engine", {{"audio", {{"state", "running"}, {"sampleRate", 48000}, {"bufferSize", 64}}}}},
                {"limits", json::object()},
                {"session", session},
                {"channelOrder", json::array()},
                {"channels", json::object()},
                {"plugins", json::object()},
                {"snapshotOrder", json::array()},
                {"snapshots", json::object()},
                {"editors", json::object()},
                {"scanner", {{"running", false}}},
                {"clients", json::array()},
                {"control", json::object()}};
}

ProjectedState projectSession(const json& session)
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, documentWithSession(session).dump()}));
    return mirror.project(kReferenceLimits);
}

json entry(const char* uid, const json& extra)
{
    json item = {{"format", "CLAP"},
                 {"uid", uid},
                 {"name", uid},
                 {"vendor", "V"},
                 {"version", "1"},
                 {"path", "$CLAP/x.clap"},
                 {"category", "audio-effect"},
                 {"numInputs", 2},
                 {"numOutputs", 2},
                 {"hasEditor", false},
                 {"isInstrument", false},
                 {"acceptsMidi", false},
                 {"sidechainChannels", 0}};
    item.update(extra);
    return item;
}
} // namespace

TEST_CASE("ws048 catalog: latency and varies-with-buffer come from plugins.catalog", "[ws048][projection]")
{
    const json doc = {
        {"plugins", json::array({entry("a", {{"latencySamples48k", 192}, {"latencyVariesWithBuffer", true}}),
                                 entry("b", {{"latencySamples48k", 0}, {"latencyVariesWithBuffer", false}})})}};
    const auto catalog = parsePluginCatalog(doc.dump());
    REQUIRE(catalog.size() == 2);
    CHECK(catalog[0].latencySamples48k == 192);
    CHECK(catalog[0].latencyVariesWithBuffer);
    CHECK(catalog[1].latencySamples48k == 0); // 0 es una medida real, no "desconocida"
    CHECK_FALSE(catalog[1].latencyVariesWithBuffer);
}

TEST_CASE("ws048 catalog: absent, negative or unreadable latency is unknown (-1)", "[ws048][projection]")
{
    const json doc = {
        {"plugins", json::array({entry("antiguo", json::object()), entry("negativo", {{"latencySamples48k", -1}}),
                                 entry("muy-negativo", {{"latencySamples48k", -40}}),
                                 entry("texto", {{"latencySamples48k", "mucha"}}),
                                 entry("nulo", {{"latencySamples48k", nullptr}})})}};
    const auto catalog = parsePluginCatalog(doc.dump());
    REQUIRE(catalog.size() == 5);
    for (const auto& plugin : catalog)
    {
        INFO(plugin.ref.uid);
        CHECK(plugin.latencySamples48k == -1);
        CHECK_FALSE(plugin.latencyVariesWithBuffer);
    }
    // El resto de campos sigue leyéndose igual.
    CHECK(catalog[0].ref.name == "antiguo");
    CHECK(catalog[0].numOutputs == 2);
}

TEST_CASE("ws048 session: the budget is projected into the rack state", "[ws048][projection]")
{
    const auto projected = projectSession({{"id", "s"}, {"name", "Bar"}, {"dirty", false}, {"latencyBudgetMs", 5.5}});
    CHECK(projected.session.latencyBudgetMs == 5.5f);
    const auto rack = projectRackState(projected, {});
    CHECK(rack.latencyBudgetMs == 5.5f);
}

TEST_CASE("ws048 session: a missing, negative or unreadable budget means no budget", "[ws048][projection]")
{
    CHECK(projectSession({{"id", "s"}, {"name", "Bar"}}).session.latencyBudgetMs == 0.0f);
    CHECK(projectSession({{"id", "s"}, {"latencyBudgetMs", -3}}).session.latencyBudgetMs == 0.0f);
    CHECK(projectSession({{"id", "s"}, {"latencyBudgetMs", "cinco"}}).session.latencyBudgetMs == 0.0f);
    CHECK(projectSession({{"id", "s"}, {"latencyBudgetMs", nullptr}}).session.latencyBudgetMs == 0.0f);
}

TEST_CASE("ws048 session: a delta on the budget reaches the projection and counts as relevant", "[ws048][projection]")
{
    StateMirror mirror;
    REQUIRE(mirror.applyFull(StateFull{1, documentWithSession({{"id", "s"}, {"latencyBudgetMs", 0}}).dump()}));
    Delta delta;
    delta.revision = 2;
    delta.ops = {DeltaOp{DeltaOpKind::Replace, "/session/latencyBudgetMs", "8"}};
    const auto applied = mirror.applyDelta(delta);
    CHECK(applied.kind == DeltaApplied::Kind::Applied);
    CHECK(applied.relevant);
    CHECK(mirror.project(kReferenceLimits).session.latencyBudgetMs == 8.0f);
}
