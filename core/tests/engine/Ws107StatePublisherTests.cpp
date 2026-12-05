// WS-107: publicación incremental del documento de estado (StatePublisher). Tras cada update() el documento publicado
// (el de state.full) debe ser igual al de buildStateDocument() y el parche devuelto, aplicado a lo que tenía un
// cliente, debe dar ese mismo documento. La medida oculta [ws107-measure] compara el coste con el camino anterior
// (documento entero + json::diff) con tantos parámetros como la sesión del soak y con una sesión muy grande.

#include "engine/StateDocument.h"
#include "engine/StatePublisher.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

using namespace backlinedsp;
using json = nlohmann::json;

namespace
{
ParamProjection makeParam(std::uint32_t id, float value)
{
    ParamProjection p;
    p.id = ParamId{id};
    p.name = "Param " + std::to_string(id);
    p.value = value;
    p.text = std::to_string(static_cast<int>(value * 100.0f)) + " %";
    p.unit = id % 3 == 0 ? "dB" : "";
    p.defaultValue = 0.5f;
    p.numSteps = id % 7 == 0 ? 4 : 0;
    p.flags = id % 5 == 0 ? (ParamFlags::Automatable | ParamFlags::Discrete) : ParamFlags::Automatable;
    return p;
}

PluginModel makePlugin(std::uint32_t id, int params, std::uint32_t firstParam = 1000)
{
    PluginModel plugin;
    plugin.id = PluginId{id};
    plugin.label = "Plugin " + std::to_string(id);
    plugin.ref.format = id % 2 == 0 ? PluginFormatId::Vst3 : PluginFormatId::Clap;
    plugin.ref.uid = "test.plugin." + std::to_string(id);
    plugin.ref.name = plugin.label;
    plugin.ref.vendor = "BacklineDSP";
    for (int i = 0; i < params; ++i)
        plugin.params.push_back(
            makeParam(firstParam + static_cast<std::uint32_t>(i), static_cast<float>(i % 10) / 10.0f));
    return plugin;
}

Snapshot captureSnapshot(const SessionModel& session, std::uint32_t id)
{
    Snapshot snapshot;
    snapshot.id = SnapshotId{id};
    snapshot.name = "Snap " + std::to_string(id);
    for (const auto& channel : session.channels)
        snapshot.channels.push_back({channel.id, channel.gainDb, channel.mute});
    for (const auto& plugin : session.plugins)
    {
        SnapshotPlugin saved{plugin.id, plugin.bypass, {}};
        for (const auto& param : plugin.params)
            saved.params.push_back({param.id, param.value});
        snapshot.plugins.push_back(std::move(saved));
    }
    return snapshot;
}

SessionModel makeSession(const std::vector<int>& paramCounts, int snapshots)
{
    SessionModel session;
    session.id = "ws107-session";
    session.name = "WS-107";
    for (std::uint32_t c = 0; c < 4; ++c)
    {
        ChannelModel channel;
        channel.id = ChannelId{c + 1};
        channel.name = "Canal " + std::to_string(c + 1);
        channel.color = "#E0A030";
        channel.in = {static_cast<int>(2 * c + 1), static_cast<int>(2 * c + 2)};
        channel.out = {1, 2};
        session.channels.push_back(std::move(channel));
    }
    std::uint32_t next = 1;
    for (std::size_t i = 0; i < paramCounts.size(); ++i, ++next)
    {
        session.plugins.push_back(makePlugin(next, paramCounts[i]));
        session.channels[i % 4].chain.push_back(PluginId{next});
    }
    session.nextId.ch = 5;
    session.nextId.pl = next;
    for (int s = 0; s < snapshots; ++s)
        session.snapshots.push_back(captureSnapshot(session, static_cast<std::uint32_t>(s + 1)));
    session.nextId.sn = static_cast<std::uint32_t>(snapshots + 1);
    return session;
}

void removePlugin(SessionModel& session, PluginId id)
{
    std::erase_if(session.plugins, [&](const PluginModel& p) { return p.id == id; });
    for (auto& channel : session.channels)
        std::erase(channel.chain, id);
}

/// Motor de juguete: modelo, publicador y lo que tendría un cliente que aplica cada delta.
struct Rig
{
    SessionModel session;
    GestureMap gestures;
    std::vector<ClientInfo> clients;
    bool dirty = false;
    StatePublisher publisher;
    json client;

    StateInputs inputs() const
    {
        StateInputs in{session, EditionLimits{}, "", dirty, false, clients, gestures};
        return in;
    }

    void start()
    {
        publisher.reset(inputs());
        client = publisher.document();
        REQUIRE(client == buildStateDocument(inputs()));
    }

    json publish()
    {
        const auto in = inputs();
        const auto ops = publisher.update(in);
        const auto expected = buildStateDocument(in);
        CHECK(publisher.document() == expected);
        if (!ops.empty())
            client.patch_inplace(ops);
        CHECK(client == expected);
        CHECK(publisher.fallbacks() == 0);
        return ops;
    }
};

bool hasPath(const json& ops, const std::string& path)
{
    return std::any_of(ops.begin(), ops.end(), [&](const json& op) { return op.at("path") == path; });
}
} // namespace

TEST_CASE("ws107 publisher: a param change patches only that param", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({4, 6}, 1);
    rig.start();

    rig.session.plugins[1].params[2].value = 0.25f;
    rig.session.plugins[1].params[2].text = "25 %";
    const auto ops = rig.publish();
    REQUIRE(ops.size() == 2);
    CHECK(ops[0] == json{{"op", "replace"}, {"path", "/plugins/pl2/params/1002/value"}, {"value", 0.25}});
    CHECK(ops[1] == json{{"op", "replace"}, {"path", "/plugins/pl2/params/1002/text"}, {"value", "25 %"}});

    CHECK(rig.publish().empty()); // nada cambió

    rig.dirty = true; // parte ligera: como antes, por json::diff
    const auto light = rig.publish();
    REQUIRE(light.size() == 1);
    CHECK(light[0].at("path") == "/session/dirty");
}

TEST_CASE("ws107 publisher: metadata, gestures and non-finite values", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({5, 3}, 0);
    rig.start();
    auto& p = rig.session.plugins[0].params[1];

    p.name = "Threshold";
    p.unit = "dB";
    p.defaultValue = 0.75f;
    p.numSteps = 12;
    p.flags = ParamFlags::Automatable | ParamFlags::Hidden;
    const auto meta = rig.publish();
    CHECK(hasPath(meta, "/plugins/pl1/params/1001/name"));
    CHECK(hasPath(meta, "/plugins/pl1/params/1001/flags"));

    rig.gestures[{1, 1001}] = 7;
    CHECK(hasPath(rig.publish(), "/plugins/pl1/params/1001/gesture"));
    rig.gestures[{1, 1001}] = 9; // otro cliente toma el control
    rig.publish();
    rig.gestures.clear();
    rig.publish();

    // El documento escribe 0 para un no finito: NaN sobre 0 no cambia nada; NaN sobre 0.4 sí.
    rig.session.plugins[0].params[0].value = std::numeric_limits<float>::quiet_NaN();
    CHECK(rig.publish().empty()); // el parámetro 1000 valía 0
    rig.session.plugins[0].params[4].value = std::numeric_limits<float>::infinity();
    CHECK(hasPath(rig.publish(), "/plugins/pl1/params/1004/value"));
    rig.session.plugins[0].params[4].value = -0.0f;
    rig.publish();
}

TEST_CASE("ws107 publisher: plugins loaded, removed and replaced", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({4, 6, 2}, 1);
    rig.start();

    // plugin.load: el `add` del plugin lleva sus parámetros
    rig.session.plugins.push_back(makePlugin(4, 5));
    rig.session.channels[1].chain.push_back(PluginId{4});
    const auto added = rig.publish();
    const auto add =
        std::find_if(added.begin(), added.end(), [](const json& op) { return op["path"] == "/plugins/pl4"; });
    REQUIRE(add != added.end());
    CHECK((*add)["value"]["params"].size() == 5);
    CHECK((*add)["value"]["paramOrder"].size() == 5);

    // y después se edita como los demás
    rig.session.plugins.back().params[3].value = 0.9f;
    CHECK(hasPath(rig.publish(), "/plugins/pl4/params/1003/value"));

    // plugin.remove
    removePlugin(rig.session, PluginId{2});
    CHECK(hasPath(rig.publish(), "/plugins/pl2"));

    // plugin.replace: otro plugin con otros parámetros en el mismo nodo
    auto replaced = makePlugin(1, 3, 5000);
    rig.session.plugins[0].params = replaced.params;
    rig.session.plugins[0].ref.uid = "otro.plugin";
    const auto swap = rig.publish();
    CHECK(hasPath(swap, "/plugins/pl1/params"));
    CHECK(hasPath(swap, "/plugins/pl1/paramOrder"));

    // mismo id quitado y vuelto a poner en el mismo publish (session.load): sigue exacto
    removePlugin(rig.session, PluginId{3});
    rig.session.plugins.push_back(makePlugin(3, 7, 9000));
    rig.session.channels[2].chain.push_back(PluginId{3});
    rig.publish();

    // ids de parámetro repetidos (el documento se queda con el último)
    rig.session.plugins[0].params.push_back(rig.session.plugins[0].params[0]);
    rig.session.plugins[0].params.back().value = 0.33f;
    rig.publish();
    rig.session.plugins[0].params[0].value = 0.66f; // el primero de los repetidos: el documento no cambia
    rig.publish();
    rig.session.plugins[0].params.back().value = 0.11f;
    rig.publish();

    rig.session.plugins.clear();
    for (auto& channel : rig.session.channels)
        channel.chain.clear();
    rig.publish();
}

TEST_CASE("ws107 publisher: snapshots saved, updated, reshaped and deleted", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({4, 6}, 2);
    rig.start();

    // snapshot.save: el `add` lleva los valores guardados
    rig.session.plugins[0].params[1].value = 0.8f;
    rig.session.snapshots.push_back(captureSnapshot(rig.session, 3));
    const auto saved = rig.publish();
    const auto add =
        std::find_if(saved.begin(), saved.end(), [](const json& op) { return op["path"] == "/snapshots/sn3"; });
    REQUIRE(add != saved.end());
    CHECK((*add)["value"]["plugins"]["pl1"]["params"]["1001"] == 0.8);

    // snapshot.update: sólo los valores que cambiaron
    rig.session.plugins[1].params[5].value = 0.05f;
    rig.session.plugins[1].bypass = true;
    rig.session.snapshots[0] = captureSnapshot(rig.session, 1);
    const auto updated = rig.publish();
    CHECK(hasPath(updated, "/snapshots/sn1/plugins/pl2/params/1005"));
    CHECK(hasPath(updated, "/snapshots/sn1/plugins/pl2/bypass"));

    // recall y snapshot activo (parte ligera) con canales
    rig.session.activeSnapshot = SnapshotId{1};
    rig.session.channels[0].gainDb = -6.0f;
    rig.session.snapshots[1].channels[0].gainDb = -3.0f;
    rig.publish();

    // otra forma: un plugin que ya no está en el snapshot
    rig.session.snapshots[1].plugins.pop_back();
    CHECK(hasPath(rig.publish(), "/snapshots/sn2/plugins"));

    // snapshot.delete
    rig.session.snapshots.erase(rig.session.snapshots.begin());
    rig.session.activeSnapshot.reset();
    CHECK(hasPath(rig.publish(), "/snapshots/sn1"));

    rig.session.snapshots.clear();
    rig.publish();
}

TEST_CASE("ws107 publisher: random edits keep the published document exact", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({3, 40, 7, 120}, 2);
    rig.start();
    std::mt19937 rng(107);
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(rng() % std::max<std::size_t>(n, 1)); };
    std::uint32_t nextPlugin = rig.session.nextId.pl;
    std::uint32_t nextSnapshot = rig.session.nextId.sn;
    for (int step = 0; step < 400; ++step)
    {
        auto& s = rig.session;
        switch (rng() % 12)
        {
        case 0:
        case 1:
        case 2: // param.set (uno o varios, como un recall o un gesto rápido)
            for (int k = 0, n = 1 + static_cast<int>(rng() % 20); k < n && !s.plugins.empty(); ++k)
            {
                auto& plugin = s.plugins[pick(s.plugins.size())];
                if (plugin.params.empty())
                    continue;
                auto& param = plugin.params[pick(plugin.params.size())];
                param.value = static_cast<float>(rng() % 1001) / 1000.0f;
                param.text = std::to_string(rng() % 100) + " dB";
            }
            break;
        case 3: // gesto
            if (!s.plugins.empty() && !s.plugins[0].params.empty())
            {
                const std::pair<std::uint32_t, std::uint32_t> key{s.plugins[0].id.value,
                                                                  s.plugins[0].params[0].id.value};
                if (rig.gestures.count(key) != 0)
                    rig.gestures.erase(key);
                else
                    rig.gestures[key] = 1 + static_cast<std::uint32_t>(rng() % 3);
            }
            break;
        case 4: // plugin.load
        {
            const auto id = nextPlugin++;
            s.plugins.push_back(
                makePlugin(id, static_cast<int>(rng() % 30), 1000 + static_cast<std::uint32_t>(rng() % 3)));
            s.channels[pick(4)].chain.push_back(PluginId{id});
            break;
        }
        case 5: // plugin.remove
            if (!s.plugins.empty())
                removePlugin(s, s.plugins[pick(s.plugins.size())].id);
            break;
        case 6: // plugin.replace
            if (!s.plugins.empty())
            {
                auto& plugin = s.plugins[pick(s.plugins.size())];
                plugin.params = makePlugin(plugin.id.value, static_cast<int>(rng() % 25), 2000).params;
            }
            break;
        case 7: // snapshot.save
            s.snapshots.push_back(captureSnapshot(s, nextSnapshot++));
            break;
        case 8: // snapshot.update
            if (!s.snapshots.empty())
            {
                auto& snapshot = s.snapshots[pick(s.snapshots.size())];
                const auto keep = snapshot.id;
                snapshot = captureSnapshot(s, keep.value);
            }
            break;
        case 9: // snapshot.delete
            if (!s.snapshots.empty())
                s.snapshots.erase(s.snapshots.begin() + static_cast<std::ptrdiff_t>(pick(s.snapshots.size())));
            break;
        case 10: // controles de canal y bypass (parte ligera)
            s.channels[pick(4)].gainDb = -static_cast<float>(rng() % 24);
            if (!s.plugins.empty())
                s.plugins[pick(s.plugins.size())].bypass = rng() % 2 == 0;
            break;
        default: // clientes y sesión sucia
            rig.dirty = !rig.dirty;
            if (rig.clients.size() < 3)
                rig.clients.push_back(
                    {static_cast<std::uint32_t>(rig.clients.size() + 1), ClientKind::Cli, "cli", "", true});
            else
                rig.clients.clear();
            break;
        }
        rig.publish();
    }
}

TEST_CASE("ws107 publisher: repeated plugin ids fall back to the exact diff", "[engine][ws107]")
{
    Rig rig;
    rig.session = makeSession({4, 3}, 1);
    rig.start();
    rig.session.plugins.push_back(makePlugin(2, 6)); // id repetido: no debería pasar, pero el documento sigue exacto
    rig.publish();
    rig.session.plugins.back().params[0].value = 0.42f;
    rig.publish();
    rig.session.plugins.pop_back();
    rig.publish();
}

// Medida (oculta): coste de publicar un cambio con tantos parámetros como la sesión del soak (Saturn 2 expone 949) y
// con una sesión muy grande (10 000 más). Camino anterior (documento entero + json::diff) frente a StatePublisher.
TEST_CASE("ws107 measure: publish cost with many parameters", "[.][ws107-measure]")
{
    using Clock = std::chrono::steady_clock;
    for (const auto& counts : {std::vector<int>{7, 8, 136, 949, 7}, std::vector<int>{7, 8, 136, 949, 10000}})
    {
        auto session = makeSession(counts, 4);
        std::size_t total = 0;
        for (const auto c : counts)
            total += static_cast<std::size_t>(c);
        StateInputs in{session, EditionLimits{}, "", false, false, {}, {}};
        StatePublisher publisher;
        publisher.reset(in);
        json last = buildStateDocument(in);
        const auto bytes = last.dump().size();
        std::mt19937 rng(107);
        std::vector<double> oldMs;
        std::vector<double> newMs;
        constexpr int kRounds = 60;
        for (int round = 0; round < kRounds; ++round)
        {
            auto& plugin = session.plugins[static_cast<std::size_t>(rng() % session.plugins.size())];
            auto& param = plugin.params[static_cast<std::size_t>(rng() % plugin.params.size())];
            param.value = static_cast<float>(rng() % 1001) / 1000.0f;
            param.text = std::to_string(rng() % 100) + " %";

            auto t0 = Clock::now();
            auto fresh = buildStateDocument(in);
            const auto patch = json::diff(last, fresh);
            last = std::move(fresh);
            oldMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());

            t0 = Clock::now();
            const auto ops = publisher.update(in);
            newMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            REQUIRE(ops.size() == patch.size());
        }
        CHECK(publisher.document() == last);
        std::sort(oldMs.begin(), oldMs.end());
        std::sort(newMs.begin(), newMs.end());
        const auto median = [](const std::vector<double>& v) { return v[v.size() / 2]; };
        std::cout << "[ws107-measure] " << total << " parametros, 4 snapshots, documento " << bytes / 1024
                  << " KB: param.set publicado en " << median(oldMs)
                  << " ms (antes: documento entero + json::diff, max " << oldMs.back() << ") frente a " << median(newMs)
                  << " ms (StatePublisher, max " << newMs.back() << ")" << std::endl;
        CHECK(median(newMs) * 5.0 < median(oldMs));

        // Recall: cambian todos los parámetros del plugin grande (delta grande en los dos caminos).
        auto& big = session.plugins[3];
        for (auto& p : big.params)
            p.value = 1.0f - p.value;
        auto t0 = Clock::now();
        auto fresh = buildStateDocument(in);
        const auto patch = json::diff(last, fresh);
        const double oldRecall = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        t0 = Clock::now();
        const auto ops = publisher.update(in);
        const double newRecall = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        CHECK(publisher.document() == fresh);
        std::cout << "[ws107-measure] recall de " << big.params.size() << " parametros: " << oldRecall << " ms antes, "
                  << newRecall << " ms con StatePublisher (" << ops.size() << " operaciones, antes " << patch.size()
                  << ")" << std::endl;
    }
}
