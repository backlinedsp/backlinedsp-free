// WS-220 (a): «Escuchar sin plugin». Lógica de las retenciones genéricas (ListenHolds<PluginId>, reloj inyectado) y
// AudioHost::setListenBypass: el bypass que ve el grafo es `guardado O escuchado`, sin recompilar, sin tocar la sesión,
// con el mismo render que `bypass = true` y vuelta bit a bit al soltar. Sin hardware ni ventanas. ASCII en los nombres
// de TEST_CASE (ctest).

#include "Ws056Support.h"
#include "backlinedsp/protocol/Protocol.h"
#include "backlinedsp/session/SessionIo.h"
#include "engine/InputListenHolds.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
constexpr std::uint64_t kLease = kInputListenLeaseMs;
const PluginId kPl1{1};
const PluginId kPl2{2};

std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}
} // namespace

// --- retenciones (a-CA3) -----------------------------------------------------------------------------------------

TEST_CASE("ws220a holds: two clients hold a plugin and each releases only its own", "[ws220a][holds]")
{
    PluginListenHolds holds;
    holds.hold(kPl1, 10, 0, kLease);
    holds.hold(kPl1, 11, 0, kLease);
    holds.hold(kPl2, 10, 0, kLease);
    CHECK(holds.keys() == std::vector<PluginId>{kPl1, kPl2});
    holds.release(kPl1, 10);
    holds.release(kPl1, 10); // otra vez, sin tenerla: nada cambia
    CHECK(holds.listening(kPl1));
    holds.release(kPl1, 11);
    CHECK_FALSE(holds.listening(kPl1));
    CHECK(holds.listening(kPl2));
}

TEST_CASE("ws220a holds: expiry at 2000 ms with an injected clock, renewal and last holder", "[ws220a][holds][expiry]")
{
    PluginListenHolds holds;
    holds.hold(kPl1, 10, 0, kLease);
    holds.hold(kPl1, 11, 1000, kLease);
    CHECK(holds.expire(1999).empty());
    const auto first = holds.expire(2000); // vence A; B sigue: el plugin sigue escuchandose
    REQUIRE(first.size() == 1);
    CHECK(first[0].client == 10);
    CHECK(first[0].channel == kPl1);
    CHECK_FALSE(first[0].channelStopped);
    holds.hold(kPl1, 11, 2500, kLease); // renovacion de B
    CHECK(holds.expire(3000).empty());
    const auto last = holds.expire(4500);
    REQUIRE(last.size() == 1);
    CHECK(last[0].channelStopped);
    CHECK(holds.size() == 0);
}

TEST_CASE("ws220a holds: dropping a client, a plugin or everything", "[ws220a][holds]")
{
    PluginListenHolds holds;
    holds.hold(kPl1, 10, 0, kLease);
    holds.hold(kPl2, 10, 0, kLease);
    holds.hold(kPl2, 11, 0, kLease);
    holds.dropClient(10); // el cliente cae
    CHECK(holds.keys() == std::vector<PluginId>{kPl2});
    holds.dropKey(kPl2); // el plugin se quita o cambia de canal
    CHECK(holds.size() == 0);
    holds.hold(kPl1, 10, 0, kLease);
    holds.clear(); // session.new / session.load
    CHECK(holds.size() == 0);
}

// --- AudioHost (a-CA1, a-CA2) ------------------------------------------------------------------------------------

TEST_CASE("ws220a host: listening bypasses the plugin like bypass=true, without recompiling or touching the session",
          "[ws220a][host]")
{
    // ch1: entrada 1 (0,25) -> TestPlugin a -12 dB -> salida 1.
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{kPl1, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    auto out = rig.renderAll(20);
    const float processed = out[0].back();
    CHECK(processed == Approx(0.25f * std::pow(10.0f, -12.0f / 20.0f)).margin(1e-4));
    const auto generation = rig.generation();
    const std::string saved = serializeSession(rig.session);

    // Pulsar: suena el seco, la generacion del grafo no cambia (no recompila) y la sesion queda igual.
    const std::vector<PluginId> listening{kPl1};
    rig.host->setListenBypass(listening, rig.session, rig.soloed);
    out = rig.renderAll(20);
    const float listened = out[0].back();
    CHECK(listened == 0.25f);
    CHECK(rig.generation() == generation);
    CHECK(serializeSession(rig.session) == saved);
    CHECK_FALSE(rig.session.plugins[0].bypass);

    // Mismo render que el bypass normal de la sesion.
    rig.host->setListenBypass({}, rig.session, rig.soloed);
    REQUIRE(rig.apply(PluginBypass{kPl1, true}).ok());
    out = rig.renderAll(20);
    CHECK(out[0].back() == listened);
    REQUIRE(rig.apply(PluginBypass{kPl1, false}).ok());

    // Soltar: vuelve bit a bit al render de antes.
    out = rig.renderAll(20);
    CHECK(out[0].back() == processed);
}

TEST_CASE("ws220a host: the effective bypass is saved OR listened", "[ws220a][host]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{kPl1, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    const float processed = rig.renderAll(20)[0].back();
    const std::vector<PluginId> listening{kPl1};

    // Ya en bypass: escuchar no cambia nada audible y soltar lo deja en bypass.
    REQUIRE(rig.apply(PluginBypass{kPl1, true}).ok());
    CHECK(rig.renderAll(20)[0].back() == 0.25f);
    rig.host->setListenBypass(listening, rig.session, rig.soloed);
    CHECK(rig.renderAll(20)[0].back() == 0.25f);
    rig.host->setListenBypass({}, rig.session, rig.soloed);
    CHECK(rig.renderAll(20)[0].back() == 0.25f);
    CHECK(rig.session.plugins[0].bypass);

    // Escuchando, quitar el bypass guardado no hace volver al plugin; soltar si.
    rig.host->setListenBypass(listening, rig.session, rig.soloed);
    REQUIRE(rig.apply(PluginBypass{kPl1, false}).ok());
    CHECK(rig.renderAll(20)[0].back() == 0.25f);
    rig.host->setListenBypass({}, rig.session, rig.soloed);
    CHECK(rig.renderAll(20)[0].back() == processed);
}

TEST_CASE("ws220a host: a commit keeps the listen and replaceSession clears it", "[ws220a][host]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{kPl1, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    const float processed = rig.renderAll(20)[0].back();

    rig.host->setListenBypass(std::vector<PluginId>{kPl1}, rig.session, rig.soloed);
    CHECK(rig.renderAll(20)[0].back() == 0.25f);
    // Un commit (plugin.load en ch2) recompila: el plugin de ch1 sigue escuchado.
    REQUIRE(rig.apply(PluginLoad{ChannelId{2}, std::nullopt, fakeRef(kFakeDelay64)}).ok());
    CHECK(rig.renderAll(30)[0].back() == 0.25f);

    // session.new / session.load: la sesion nueva reutiliza ids; nadie escucha en ella.
    rig.host->replaceSession(rig.session, rig.soloed);
    CHECK(rig.renderAll(30)[0].back() == Approx(processed).margin(1e-4));
}
