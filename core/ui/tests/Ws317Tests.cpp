// WS-317: el hilo de red de ProtocolRackSource no compone texto (i18n::tr y numberStyle sólo en el hilo de la
// interfaz). Motor real en el propio proceso (patrón de ProtocolRackSourceTests); sin ventanas ni audio ni entrada
// simulada. ASCII en los nombres de los casos (ctest/Windows).
//
// La medida del presupuesto (casos «measure») sólo corre con la variable BACKLINEDSP_WS317_MEASURE definida: no forma
// parte de la suite normal.

#include "WaitUntil.h"
#include "Ws025Support.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"
#include "backlinedsp/session/StripBridge.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/RackLogic.h"
#include "backlinedsp/ui/rack/StateProjection.h"
#include "protocol/Env.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;

namespace
{
constexpr const char* kArrow = "\xE2\x86\x92";

/// Una fuente conectada a un motor real, con el hilo de la prueba haciendo de hilo de la interfaz.
struct Rig
{
    explicit Rig(const SessionModel& session) : engine(session)
    {
        source.setListener([this](const RackChange& change) { changes.push_back(change); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 20000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    const ChannelView& channel(std::uint32_t id) const
    {
        for (const auto& c : source.state().channels)
            if (c.id.value == id)
                return c;
        FAIL("canal inexistente en el estado");
        return source.state().channels.front();
    }

    TestEngine engine;
    ProtocolRackSource source;
    double clock = 0.0;
    std::vector<RackChange> changes;
};
} // namespace

TEST_CASE("ws317 network thread never calls i18n", "[ws317][source]")
{
    // El hilo de la prueba es el dueño de la biblioteca (como el hilo de mensajes en el producto).
    i18n::resetForTests();
    i18n::detail::resetThreadViolationsForTests();

    Rig rig(routingSession());

    // Una rama paralela en ch1, un envio a la key de pl2 desde ch2 y un cambio de mute: cuadros completos y deltas.
    REQUIRE(rig.source.connect(ChannelId{1}, {EndpointKind::In, 0}, {EndpointKind::Plugin, 2}, InputPort::Main) ==
            CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.channel(1).shape == ChannelShape::Parallel; }));
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toSidechain(PluginId{2}), true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.channel(2).sends.empty(); }));
    REQUIRE(rig.source.setMute(ChannelId{3}, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.channel(3).mute; }));
    // Un cuadro mas por si el motor aun publica algo: el hilo de red ya ha tenido todas las ocasiones de componer.
    REQUIRE(rig.source.setMute(ChannelId{3}, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.channel(3).mute; }));

    // El hilo de red no ha llamado nunca a la biblioteca.
    const int violations = i18n::detail::threadViolationCountForTests();
    INFO("llamadas a i18n desde un hilo que no es el dueño: " << violations);
    CHECK(violations == 0);

    // Y el texto compuesto en el hilo de la interfaz sigue ahi.
    CHECK_FALSE(rig.channel(1).shapeReason.empty());
    REQUIRE_FALSE(rig.channel(2).sends.empty());
    CHECK(rig.channel(2).sends[0].text.find(kArrow) != std::string::npos);
    const auto& slots = rig.channel(1).slots;
    const auto slot = std::find_if(slots.begin(), slots.end(), [](const SlotView& s) { return s.id == PluginId{2}; });
    REQUIRE(slot != slots.end());
    CHECK_FALSE(slot->scBadge.empty());
    REQUIRE_FALSE(rig.source.state().snapshots.empty());
    const auto lines = snapshotLines(rig.source.state(), rig.source.state().snapshots.front());
    REQUIRE_FALSE(lines.channels.empty());
    CHECK(lines.channels.front().find("dB") != std::string::npos);
    REQUIRE_FALSE(lines.plugins.empty());
}

TEST_CASE("ws317 renaming a channel updates the snapshot lines and the send destination", "[ws317][source]")
{
    i18n::resetForTests();
    i18n::detail::resetThreadViolationsForTests();
    Rig rig(routingSession());
    // ch2 manda a la key de pl2 (en ch1): su envio nombra a ch1 y la lista del snapshot nombra a los canales.
    REQUIRE(rig.source.addSend(ChannelId{2}, SendTarget::toSidechain(PluginId{2}), true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return !rig.channel(2).sends.empty(); }));
    CHECK(rig.channel(2).sends[0].text.find("Voz principal") != std::string::npos);
    const auto before = snapshotLines(rig.source.state(), rig.source.state().snapshots.front());
    REQUIRE_FALSE(before.channels.empty());
    CHECK(before.channels.front().find("Voz principal") != std::string::npos);

    const auto marked = [](const std::vector<RackChange>& changes, std::uint32_t id)
    {
        return std::any_of(
            changes.begin(), changes.end(), [id](const RackChange& c)
            { return std::find(c.channels.begin(), c.channels.end(), ChannelId{id}) != c.channels.end(); });
    };
    rig.changes.clear();
    REQUIRE(rig.source.renameChannel(ChannelId{1}, "Coro") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.channel(1).name == "Coro"; }));
    // RackView refresca la vista Snapshots con `!change.channels.empty()` (y `change.snapshots`): el renombrado lo
    // marca, y marca tambien al OTRO canal (ch2) que enseña ese nombre como destino de su envio.
    CHECK(marked(rig.changes, 1));
    CHECK(marked(rig.changes, 2));
    // El destino del envio de ch2 se recompone con el cuadro (aunque ch2 no cambie), antes de que la vista lo vea.
    CHECK(rig.channel(2).sends[0].text.find("Coro") != std::string::npos);
    CHECK(rig.channel(2).sends[0].text.find("Voz principal") == std::string::npos);
    // Y la lista del snapshot se recompone con el estado nuevo (la vista lo hace en refresh()).
    const auto after = snapshotLines(rig.source.state(), rig.source.state().snapshots.front());
    REQUIRE(after.channels.size() == before.channels.size());
    CHECK(after.channels.front().find("Coro") != std::string::npos);
    CHECK(after.channels.front().find("Voz principal") == std::string::npos);

    // Y al reves: ch2 es el ORIGEN de la key de pl2 (ch1): renombrar ch2 marca a ch1 y su rotulo de key lleva el nombre
    // nuevo.
    const auto slotOfPl2 = [&]
    {
        const auto& slots = rig.channel(1).slots;
        return std::find_if(slots.begin(), slots.end(), [](const SlotView& sl) { return sl.id == PluginId{2}; });
    };
    REQUIRE(slotOfPl2() != rig.channel(1).slots.end());
    CHECK(slotOfPl2()->scBadge.find("Voz 2") != std::string::npos);
    rig.changes.clear();
    REQUIRE(rig.source.renameChannel(ChannelId{2}, "Apoyo") == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.channel(2).name == "Apoyo"; }));
    CHECK(marked(rig.changes, 2));
    CHECK(marked(rig.changes, 1));
    CHECK(slotOfPl2()->scBadge.find("Apoyo") != std::string::npos);
    CHECK(slotOfPl2()->scBadge.find("Voz 2") == std::string::npos);
    CHECK(i18n::detail::threadViolationCountForTests() == 0);
}

TEST_CASE("ws317 buildRackData and ChainText Skip leave the translated texts empty", "[ws317][logic]")
{
    const auto session = routingSession();
    auto rack = buildRackData(session, EditionLimits::unlimited(), {}, false);
    for (const auto& c : rack.channels)
    {
        CHECK(c.shapeReason.empty());
        for (const auto& line : c.sends)
            CHECK(line.text.empty());
        for (const auto& slot : c.slots)
            CHECK(slot.scBadge.empty());
    }
    const auto skipped = buildChainState(session, ChannelId{1}, ChainText::Skip);
    const auto composed = buildChainState(session, ChannelId{1}, ChainText::Compose);
    REQUIRE(skipped.nodes.size() == composed.nodes.size());
    CHECK(skipped.shapeReason.empty());
    for (std::size_t i = 0; i < skipped.nodes.size(); ++i)
    {
        // Misma estructura y mismas posiciones; sólo cambian las etiquetas traducidas.
        CHECK(skipped.nodes[i].id == composed.nodes[i].id);
        CHECK(skipped.nodes[i].column == composed.nodes[i].column);
        CHECK(skipped.nodes[i].row == composed.nodes[i].row);
        if (skipped.nodes[i].kind == ChainNodeKind::Plugin)
            CHECK(skipped.nodes[i].label == composed.nodes[i].label);
    }
    CHECK(skipped.totalLatencyMs == composed.totalLatencyMs);
    // `composeRackTexts` completa lo que `buildRackData` dejó vacío: el mismo resultado que `buildRackState`.
    composeRackTexts(rack, session);
    const auto full = buildRackState(session, EditionLimits::unlimited(), {}, false);
    REQUIRE(rack.channels.size() == full.channels.size());
    for (std::size_t i = 0; i < rack.channels.size(); ++i)
        CHECK(rack.channels[i] == full.channels[i]);
    CHECK(rack.snapshots == full.snapshots);
}

// ---- Medida del presupuesto (sólo con BACKLINEDSP_WS317_MEASURE)
// -------------------------------------------------------
namespace
{
struct Stats
{
    double median = 0.0, mean = 0.0, p95 = 0.0, max = 0.0;
    std::size_t n = 0;
};

Stats statsOf(std::vector<double> v)
{
    Stats s;
    if (v.empty())
        return s;
    std::sort(v.begin(), v.end());
    s.n = v.size();
    s.median = v[v.size() / 2];
    s.mean = std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    s.p95 = v[static_cast<std::size_t>(static_cast<double>(v.size()) * 0.95)];
    s.max = v.back();
    return s;
}

void report(const char* label, const Stats& s)
{
    std::cout << "MEDIDA " << label << ": n=" << s.n << " mediana=" << s.median << " ms media=" << s.mean
              << " ms p95=" << s.p95 << " ms max=" << s.max << " ms\n";
}

double msSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

/// Sesión de referencia de WS-021: 64 canales x 8 plugins x 8 envíos (a 8 buses estéreo con 1 plugin) y 32 snapshots de
/// alcance completo (todos los canales, plugins y envíos).
SessionModel bigSession()
{
    constexpr std::uint32_t kChannels = 64, kPlugins = 8, kBuses = 8, kSnapshots = 32;
    SessionModel s;
    s.id = "00000000-0000-4000-8000-000000000317";
    s.name = "WS-317 medida";
    s.audio.sampleRate = 48000.0;
    std::uint32_t plugin = 0, node = 0;
    const auto addPlugin = [&](ChannelModel& c)
    {
        ++plugin;
        PluginModel p;
        p.id = PluginId{plugin};
        p.label = "Plugin " + std::to_string(plugin);
        p.ref.format = PluginFormatId::Vst3;
        p.ref.uid = "WS317-" + std::to_string(plugin);
        p.ref.name = "Medida " + std::to_string(plugin % 17);
        p.ref.vendor = "Banco de pruebas";
        p.ref.version = "1.0.0";
        s.plugins.push_back(std::move(p));
        c.chain.push_back(PluginId{plugin});
    };
    for (std::uint32_t i = 1; i <= kChannels; ++i)
    {
        ChannelModel c;
        c.id = ChannelId{i};
        c.name = "Canal " + std::to_string(i);
        c.color = "#30A0E0";
        c.in = {static_cast<int>(i)};
        c.out = {1, 2};
        c.gainDb = -3.0f;
        for (std::uint32_t k = 0; k < kPlugins; ++k)
            addPlugin(c);
        for (std::uint32_t b = 0; b < kBuses; ++b)
        {
            SendModel send;
            send.id = makeNodeId(NodeSpace::Host, ++node);
            send.toBus = ChannelId{kChannels + 1 + b};
            send.gainDb = -12.0f;
            c.sends.push_back(send);
        }
        s.channels.push_back(std::move(c));
    }
    for (std::uint32_t b = 0; b < kBuses; ++b)
    {
        ChannelModel c;
        c.id = ChannelId{kChannels + 1 + b};
        c.name = "Bus " + std::to_string(b + 1);
        c.color = "#A060E0";
        c.kind = ChannelKind::Bus;
        c.busWidth = 2;
        c.out = {1, 2};
        addPlugin(c);
        s.channels.push_back(std::move(c));
    }
    for (std::uint32_t n = 1; n <= kSnapshots; ++n)
    {
        Snapshot sn;
        sn.id = SnapshotId{n};
        sn.name = "Cue " + std::to_string(n);
        sn.scope = SnapshotScope::All;
        for (const auto& c : s.channels)
            sn.channels.push_back({c.id, -1.5f * static_cast<float>(n % 5), n % 7 == 0 && c.id.value % 3 == 0, {}});
        for (const auto& p : s.plugins)
        {
            SnapshotPlugin sp;
            sp.plugin = p.id;
            sp.bypass = (n + p.id.value) % 9 == 0;
            sn.plugins.push_back(std::move(sp));
        }
        for (const auto& c : s.channels)
            for (const auto& send : c.sends)
                sn.sends.push_back({send.id, send.gainDb, false, {}});
        s.snapshots.push_back(std::move(sn));
    }
    s.activeSnapshot = SnapshotId{1};
    s.nextId.ch = kChannels + kBuses + 1;
    s.nextId.pl = plugin + 1;
    s.nextId.sn = kSnapshots + 1;
    s.nextId.nd = node + 1;
    return s;
}

/// `composeRackTexts` sólo existe después de WS-317: la medida es la misma en los dos árboles (sin él devuelve -1).
template <typename R, typename S> double timeCompose(R& rack, const S& session)
{
    if constexpr (requires { composeRackTexts(rack, session); })
    {
        const auto t0 = std::chrono::steady_clock::now();
        composeRackTexts(rack, session);
        return msSince(t0);
    }
    else
        return -1.0;
}
} // namespace

TEST_CASE("ws317 measure: makeFrame, composeRackTexts and update on the WS-021 session", "[ws317][measure]")
{
    if (backlinedsp::getAppEnv("BACKLINEDSP_WS317_MEASURE").empty())
    {
        SUCCEED("medida desactivada (BACKLINEDSP_WS317_MEASURE)");
        return;
    }
    i18n::resetForTests();
    i18n::detail::setThreadViolationFatalForTests(false);
    Rig rig(bigSession());
    REQUIRE(rig.source.state().channels.size() == 72);
    REQUIRE(rig.source.state().snapshots.size() == 32);

    // 8 canales con ramas paralelas y 8 con key (envío a la key del primer plugin de otro canal).
    for (std::uint32_t c = 1; c <= 8; ++c)
    {
        const auto firstPlugin = (c - 1) * 8 + 1;
        REQUIRE(rig.source.connect(ChannelId{c}, {EndpointKind::In, 0}, {EndpointKind::Plugin, firstPlugin + 2},
                                   InputPort::Main) == CommandResult::Ok);
        REQUIRE(rig.source.addSend(ChannelId{c + 8}, SendTarget::toSidechain(PluginId{firstPlugin}), true) ==
                CommandResult::Ok);
    }
    REQUIRE(rig.waitFor(
        [&]
        {
            for (std::uint32_t c = 1; c <= 8; ++c)
                if (rig.channel(c).shape != ChannelShape::Parallel || rig.channel(c).slots.empty() ||
                    rig.channel(c + 8).sends.size() < 9)
                    return false;
            return true;
        },
        60000ms));

    // makeFrame = StateMirror::project + projectRackState (lo que hace el hilo de red con cada cuadro).
    StateFull full;
    full.revision = 1;
    full.state = rig.engine.state().dump();
    StateMirror mirror;
    REQUIRE(mirror.applyFull(full));
    const EditionLimits limits{};
    std::vector<double> project, projectRack, makeFrame, compose;
    ProjectedState projected;
    for (int i = 0; i < 70; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        projected = mirror.project(limits);
        const double a = msSince(t0);
        const auto t1 = std::chrono::steady_clock::now();
        auto rack = projectRackState(projected, {});
        const double b = msSince(t1);
        const double c = timeCompose(rack, projected.session);
        if (i < 10)
            continue; // calentamiento
        project.push_back(a);
        projectRack.push_back(b);
        makeFrame.push_back(a + b);
        if (c >= 0.0)
            compose.push_back(c);
    }
    report("project (StateMirror)", statsOf(project));
    report("projectRackState", statsOf(projectRack));
    report("makeFrame (project + projectRackState)", statsOf(makeFrame));
    if (!compose.empty())
        report("composeRackTexts", statsOf(compose));

    // update() con un cuadro entregado: un cambio de mute cada vez (delta relevante) y se mide la llamada que lo
    // recoge.
    std::vector<double> updates;
    for (int i = 0; i < 120; ++i)
    {
        const auto channel = ChannelId{static_cast<std::uint32_t>(i % 64) + 1};
        const bool want = !rig.channel(channel.value).mute;
        REQUIRE(rig.source.setMute(channel, want) == CommandResult::Ok);
        bool seen = false;
        for (int spin = 0; spin < 5000 && !seen; ++spin)
        {
            const auto before = rig.changes.size();
            rig.clock += 0.01;
            const auto t0 = std::chrono::steady_clock::now();
            rig.source.update(rig.clock);
            const double ms = msSince(t0);
            if (rig.changes.size() > before)
            {
                updates.push_back(ms);
                seen = true;
            }
            else
                std::this_thread::sleep_for(1ms);
        }
        REQUIRE(seen);
    }
    report("update() con cuadro", statsOf(updates));
    const auto upd = statsOf(updates);
    if (!compose.empty())
    {
        const auto cs = statsOf(compose);
        CHECK(cs.median <= 1.0);
        CHECK(cs.max <= 5.0);
        CHECK(upd.median <= 2.0);
        CHECK(upd.max <= 10.0);
    }
    CHECK(i18n::detail::threadViolationCountForTests() == 0);
}
