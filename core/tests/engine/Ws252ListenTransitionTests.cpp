// WS-252 (parte a2) · Disponibilidad y transiciones del bus de escucha en AudioHost con el dispositivo SIMULADO
// (HostRig de WS-056; un segundo dispositivo de salida simulado para el cambio de dispositivo; sin hardware ni
// ventanas). CA-a4: los cinco estados de «no disponible» y nunca se compila una escucha solapada. CA-a5: al cambiar el
// destino de los solos (quitar la escucha, que pase a estar disponible, otras salidas, otro dispositivo de salida) se
// quitan antes de que suene nada en el destino nuevo, comprobado muestra a muestra. Disponibilidad estable al reabrir
// el mismo dispositivo; una toma retirada vuelve desde el silencio (con su rampa). Condiciones de la QA de a1: C3
// (identidad de la PA con bus, envíos pre y post, mute y PÁNICO, y PA no nula) y C5 (commit tolerante con la escucha).
// Como EngineImpl, los tests vacían sus solos al recibir AudioPumpResult::soloCleared. La demostración
// [.][ws252a2-demo] es el 08-funcionamiento de a2. Nombres en ASCII.

#include "Ws056Support.h"

#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
std::function<float(int, std::int64_t)> constants(std::vector<float> values)
{
    return [values](int channel, std::int64_t)
    {
        const auto index = static_cast<std::size_t>(channel - 1);
        return index < values.size() ? values[index] : 0.0f;
    };
}

ListenConfig listenOn(std::vector<int> outputs, ListenPoint point = ListenPoint::Pfl, float levelDb = 0.0f)
{
    ListenConfig config;
    config.outputs = std::move(outputs);
    config.point = point;
    config.levelDb = levelDb;
    return config;
}

float gainOf(float db)
{
    return graph_detail::linearGain(db, false);
}

bool startWithListen(HostRig& rig, const ListenConfig& listen)
{
    rig.create();
    if (listen.designated())
        rig.host->setListen(listen);
    if (!rig.start())
        return false;
    rig.pump();
    return true;
}

bool hasListenNodes(const GraphDescription& desc)
{
    return std::any_of(desc.nodes.begin(), desc.nodes.end(), [](const NodeDesc& n) { return isListenNodeId(n.id); });
}

float peakOf(const std::vector<float>& signal, std::size_t from = 0)
{
    float peak = 0.0f;
    for (std::size_t i = from; i < signal.size(); ++i)
        peak = std::max(peak, std::fabs(signal[i]));
    return peak;
}

/// Muestras de [from, fin) distintas de `value` (comparación exacta).
std::size_t notEqual(const std::vector<float>& signal, float value, std::size_t from = 0)
{
    return static_cast<std::size_t>(
        std::count_if(signal.begin() + static_cast<std::ptrdiff_t>(std::min(from, signal.size())), signal.end(),
                      [value](float v) { return v != value; }));
}

/// Tras abrir o reabrir un dispositivo, el primer bloque del grafo entra con su fundido inicial (ADR-0006 anexo A,
/// markInitial): se mira desde el segundo.
constexpr std::size_t kAfterInitialFade = 64;

/// Lo que hace EngineImpl con cada AudioPumpResult en lo que toca a los solos: vaciarlos si llega soloCleared.
struct EngineLike
{
    HostRig& rig;
    int cleared = 0;
    std::string lastCause; ///< WS-257: causa del último `soloCleared` ("listenOutputsChanged" o "deviceChanged")

    AudioPumpResult tick(int ms = kGraphMaintenanceIntervalMs)
    {
        return absorb(rig.tick(ms));
    }

    AudioPumpResult pump()
    {
        return absorb(rig.pump());
    }

    AudioPumpResult absorb(AudioPumpResult result)
    {
        if (result.soloCleared)
        {
            // WS-257: la causa es una de las dos nuevas o vacía ("listenChanged" es el valor legado y ya no se emite);
            // cada escenario comprueba la suya exacta con `lastCause`
            CHECK((*result.soloCleared == "listenOutputsChanged" || *result.soloCleared == "deviceChanged" ||
                   result.soloCleared->empty()));
            lastCause = *result.soloCleared;
            rig.soloed.clear();
            ++cleared;
        }
        return result;
    }

    /// audio.setDevice (estricto) y pump() hasta que vuelve y el simulado corre; `openingWhenCleared` = ¿el aviso llegó
    /// mientras el dispositivo nuevo aún se abría (antes de que pudiera sonar nada)?
    bool switchDevice(const AudioDeviceSetup& setup, bool* openingWhenCleared = nullptr)
    {
        bool done = false;
        std::optional<ErrorInfo> error;
        rig.host->requestDevice(setup,
                                [&](std::optional<ErrorInfo> e)
                                {
                                    done = true;
                                    error = std::move(e);
                                });
        const auto deadline = Clock::now() + std::chrono::seconds(10);
        while (Clock::now() < deadline && !(done && rig.running()))
        {
            const int before = cleared;
            (void)pump();
            if (cleared != before && openingWhenCleared != nullptr)
                *openingWhenCleared = rig.host->runtime().opening;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done && !error.has_value() && rig.running();
    }
};

AudioDeviceSetup simulatedOutput(std::string_view outputDevice)
{
    return {std::string(audio_detail::kSimulatedBackend),
            std::string(audio_detail::kSimulatedDevice),
            std::string(outputDevice),
            48000.0,
            64,
            {},
            {}};
}

/// Sesión de referencia: ch1 (0,25) y ch2 (0,25) por la PA 1-2.
void twoChannels(HostRig& rig)
{
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2})};
    rig.session.nextId = {3, 1, 1, 1};
}

/// WS-252 (b, CA-b5; recomendación de la QA de la a2): la FORMA de la bajada de la escucha vieja, no sólo su última
/// muestra. La toma se cierra con la rampa de host de 10 ms (480 muestras): desde `level` baja sin subir nunca, sin un
/// salto mayor que la pendiente de la rampa (level/480) y llega a 0 en ≈ 480 muestras, y ahí se queda. Al quitarla o
/// cambiar sus salidas no hay un escalón de nivel antes: AudioHost conserva el nivel y el punto del bus viejo mientras
/// se cierra (condición 1 de la QA de la b).
void checkRampDown(const std::vector<float>& signal, float level)
{
    REQUIRE(signal.size() > 600);
    const float slope = level / 480.0f;
    CHECK(signal.front() >= level - 2.0f * slope); // todavía a su nivel, o en la primera muestra de la rampa
    std::size_t firstDrop = signal.size();
    std::size_t reachedZero = signal.size();
    float maxStep = 0.0f;
    bool rises = false;
    float previous = level;
    for (std::size_t i = 0; i < signal.size(); ++i)
    {
        const float step = previous - signal[i];
        rises = rises || step < 0.0f;
        maxStep = std::max(maxStep, step);
        if (firstDrop == signal.size() && signal[i] < level)
            firstDrop = i;
        if (reachedZero == signal.size() && signal[i] == 0.0f)
            reachedZero = i;
        previous = signal[i];
    }
    CHECK_FALSE(rises);
    REQUIRE(firstDrop < reachedZero);
    REQUIRE(reachedZero < signal.size());
    CHECK(reachedZero - firstDrop >= 470);
    CHECK(reachedZero - firstDrop <= 490);
    CHECK(maxStep <= slope * 1.02f);
    CHECK(peakOf(signal, reachedZero) == 0.0f); // y se queda en 0
}

void append(std::vector<std::vector<float>>& all, const std::vector<std::vector<float>>& part)
{
    if (all.empty())
        all.resize(part.size());
    for (std::size_t c = 0; c < part.size(); ++c)
        all[c].insert(all[c].end(), part[c].begin(), part[c].end());
}
} // namespace

TEST_CASE("ws252a host: availability states and the listen is never compiled overlapped",
          "[ws252a][host][listen][availability]")
{
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.25f});

    SECTION("none, invalid, no device, missing channels and ok")
    {
        HostRig rig(options);
        twoChannels(rig);
        rig.create();
        rig.host->begin(rig.session);
        rig.pump();
        CHECK(rig.host->listenStatus().state == ListenState::None);
        rig.host->setListen(listenOn({3, 4}));
        rig.pump();
        CHECK(rig.host->listenStatus().state == ListenState::NoDevice); // aún sin dispositivo abierto
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
        REQUIRE(rig.pumpUntil([&] { return rig.running(); }));
        rig.pump();
        CHECK(rig.host->listenStatus().state == ListenState::Ok);
        CHECK(rig.host->soloRouting() == SoloRouting::Listen);
        rig.host->setListen(listenOn({3, 4, 1}));
        rig.pump();
        CHECK(rig.host->listenStatus().state == ListenState::Invalid);
        rig.host->setListen(listenOn({0}));
        rig.pump();
        CHECK(rig.host->listenStatus().state == ListenState::Invalid);

        // Salidas que el dispositivo no abrió (canales explícitos 1-2: no se reabre por la escucha).
        EngineLike engine{rig};
        auto setup = simulatedOutput(audio_detail::kSimulatedDevice);
        setup.outputChannels = {1, 2};
        setup.inputChannels = {1, 2};
        REQUIRE(engine.switchDevice(setup));
        rig.host->setListen(listenOn({3, 4}));
        rig.pump();
        const auto missing = rig.host->listenStatus();
        CHECK(missing.state == ListenState::MissingChannels);
        CHECK(missing.missing == std::vector<int>{3, 4});
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
        rig.soloed = {ChannelId{1}};
        engine.tick();
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
        const auto out = rig.renderAll(20);
        CHECK(out[1].back() == 0.0f); // sin escucha disponible: el solo de siempre, en la PA
    }
    SECTION("an overlap appearing in a structural edit removes the listen in that same commit")
    {
        HostRig rig(options);
        twoChannels(rig);
        REQUIRE(startWithListen(rig, listenOn({3, 4})));
        EngineLike engine{rig};
        rig.soloed = {ChannelId{1}};
        engine.tick();
        rig.renderAll(10);
        REQUIRE(hasListenNodes(rig.host->graph().description()));

        // ch2 pasa a salir también por la 3 (la parte b lo rechazará con routing.listenOverlap; aquí, la segunda
        // barrera): el mismo commit quita la escucha; el estado lo dice con el canal.
        ChannelSet set;
        set.channelId = ChannelId{2};
        set.out = std::vector<int>{2, 3};
        REQUIRE(rig.apply(set).ok());
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
        auto out = rig.renderAll(20);
        CHECK(out[1].back() == 0.25f); // el solo no pasó a la PA: candado
        engine.pump();
        CHECK(engine.cleared == 1);
        CHECK(engine.lastCause.empty()); // WS-257 (ronda 2): sin setListen ni cambio de dispositivo: causa genérica
        CHECK(rig.soloed.empty());
        const auto status = rig.host->listenStatus();
        CHECK(status.state == ListenState::Overlap);
        CHECK(status.overlapping == std::vector<ChannelId>{ChannelId{2}});
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
        // Con el solape, un solo nuevo va a la PA (como hoy) y la escucha no se describe.
        rig.soloed = {ChannelId{1}};
        engine.tick();
        out = rig.renderAll(20);
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
        CHECK(out[1].back() == 0.0f);
    }
}

TEST_CASE("ws252a host: clearing the listen clears the solos and never solos the main",
          "[ws252a][host][listen][transition]")
{
    // CA-a5 (escucha -> PA). Solo de ch1 por la escucha; se quita la escucha. Una orden de control llega antes del pump
    // (applyEdit -> syncControls con los solos aún puestos): el candado impide que el solo pase a la PA. La PA (ch2) no
    // baja ni una muestra; la escucha vieja baja con su rampa.
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.25f});
    HostRig rig(options);
    twoChannels(rig);
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    EngineLike engine{rig};
    rig.soloed = {ChannelId{1}};
    engine.tick();
    auto out = rig.renderAll(20);
    REQUIRE(out[2].back() == 0.25f);

    rig.host->setListen(ListenConfig{}); // b (condición 1 de la QA): AudioHost conserva el nivel (0 dB) del bus viejo
    ChannelSet gain;
    gain.channelId = ChannelId{1};
    gain.gainDb = -1.0f;
    REQUIRE(rig.apply(gain).ok()); // control con los solos todavía puestos
    std::vector<std::vector<float>> all;
    append(all, rig.renderAll(10));
    engine.tick(); // entrega soloCleared y cierra la toma con su rampa
    CHECK(engine.cleared == 1);
    CHECK(engine.lastCause == "listenOutputsChanged"); // WS-257: quitar la escucha
    append(all, rig.renderAll(10));
    engine.tick();
    append(all, rig.renderAll(10));
    CHECK(notEqual(all[1], 0.25f) == 0); // ch2 en la PA, intacto en cada muestra
    CHECK(all[2].back() == 0.0f);
    checkRampDown(all[2], 0.25f); // WS-252 (b, CA-b5): la forma de la bajada de la escucha vieja
    CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
    CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
}

TEST_CASE("ws252a host: an available listen clears in place solos and never sounds them",
          "[ws252a][host][listen][transition]")
{
    // CA-a5 (PA -> escucha). La escucha 3-4 está solapada por ch3 (sale por la 3): no disponible, y el solo de ch1 es
    // el de siempre (calla ch2 y ch3 en la PA). Al quitar el solape (orden estructural: se quita ch3, que estaba
    // callada por el solo) la escucha pasa a estar disponible: el solo sale de la PA (ch2 vuelve con su rampa) y la
    // escucha no lo oye nunca: sus salidas valen 0 en cada muestra.
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.25f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {2}, {2}), channel(3, {2}, {3})};
    rig.session.nextId = {4, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    REQUIRE(rig.host->listenStatus().state == ListenState::Overlap);
    EngineLike engine{rig};
    rig.soloed = {ChannelId{1}};
    engine.tick();
    auto out = rig.renderAll(20);
    REQUIRE(out[1].back() == 0.0f); // en la PA: ch2 callado
    REQUIRE(out[2].back() == 0.0f); // y ch3 (la Sal 3) también

    REQUIRE(rig.apply(ChannelRemove{ChannelId{3}}).ok());
    std::vector<std::vector<float>> all;
    append(all, rig.renderAll(20));
    engine.tick();
    CHECK(engine.cleared == 1);
    CHECK(engine.lastCause
              .empty()); // WS-257 (ronda 2): el destino cambió sin setListen ni cambio de dispositivo: causa genérica
    append(all, rig.renderAll(20));
    CHECK(rig.host->listenStatus().state == ListenState::Ok);
    CHECK(peakOf(all[2]) == 0.0f); // la escucha nueva nunca oyó el solo
    CHECK(peakOf(all[3]) == 0.0f);
    CHECK(all[1].back() == 0.25f); // ch2 vuelve a la PA (el solo salió de ella)
    CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
}

TEST_CASE("ws252a host: changing the listen outputs clears the solos before the new outputs sound",
          "[ws252a][host][listen][transition]")
{
    // CA-a5 (escucha 3-4 -> escucha 5-6). El dispositivo abre las 6 salidas (canales explícitos). Con un control antes
    // del pump: ni la PA ni las salidas nuevas reciben una muestra del solo.
    RigOptions options;
    options.outputs = 6;
    options.input = constants({0.25f, 0.25f});
    HostRig rig(options);
    twoChannels(rig);
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    EngineLike engine{rig};
    auto setup = simulatedOutput(audio_detail::kSimulatedDevice);
    setup.outputChannels = {1, 2, 3, 4, 5, 6};
    REQUIRE(engine.switchDevice(setup));
    CHECK(engine.cleared == 0); // el mismo dispositivo: sin solos que quitar (ni los habría quitado)
    rig.soloed = {ChannelId{1}};
    engine.tick();
    auto out = rig.renderAll(20);
    REQUIRE(out[2].back() == 0.25f);

    rig.host->setListen(listenOn({5, 6}));
    ChannelSet gain;
    gain.channelId = ChannelId{1};
    gain.gainDb = -1.0f;
    REQUIRE(rig.apply(gain).ok());
    std::vector<std::vector<float>> all;
    append(all, rig.renderAll(10));
    engine.tick();
    CHECK(engine.cleared == 1);
    CHECK(engine.lastCause == "listenOutputsChanged"); // WS-257: otras salidas de escucha
    for (int i = 0; i < 3; ++i)
    {
        append(all, rig.renderAll(10));
        engine.tick();
    }
    CHECK(peakOf(all[4]) == 0.0f); // salidas nuevas: nada
    CHECK(peakOf(all[5]) == 0.0f);
    CHECK(notEqual(all[1], 0.25f) == 0); // la PA nunca en solo
    CHECK(all[2].back() == 0.0f);        // la vieja bajó con su rampa
    checkRampDown(all[2], 0.25f);        // WS-252 (b, CA-b5): y con la forma de su rampa
    CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
    // Un solo nuevo, a la escucha nueva.
    rig.soloed = {ChannelId{1}};
    engine.tick();
    out = rig.renderAll(20);
    CHECK(out[4].back() == 0.25f);
    CHECK(out[2].back() == 0.0f);
}

TEST_CASE("ws252b host: the old listen keeps its level and point while its taps close",
          "[ws252b][ws252b-cond][host][listen][transition]")
{
    // Condición 1 de la QA de la parte b. Con un solo puesto, quitar la escucha con setListen(ListenConfig{}) (cuyo
    // nivel es el de fábrica, -10 dB, y su punto PFL) o cambiar sus salidas y su nivel a la vez no mueve el nivel ni el
    // punto del bus viejo mientras su toma se cierra con la rampa de 10 ms: sus salidas bajan sin subir en ninguna
    // muestra (checkRampDown: forma completa, no sólo la última muestra). Sin el arreglo de AudioHost el bus sube de
    // -20 a -10 dB (+10 dB en los auriculares) o la toma pasa del trim (AFL) al pre (PFL) durante el cierre. La PA no
    // cambia.
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.25f});

    /// Solo de ch1, estable: devuelve el nivel de la escucha (Sal 3, igual que la 4: el canal es mono).
    const auto soloOn = [](HostRig& rig, EngineLike& engine)
    {
        rig.soloed = {ChannelId{1}};
        engine.tick();
        const auto out = rig.renderAll(20);
        REQUIRE(out[2].back() > 0.0f);
        REQUIRE(out[3].back() == out[2].back());
        return out[2].back();
    };
    /// Cambio de escucha y lo que suena después: 10 bloques ANTES del pump (sin el arreglo el nivel ya se movía en
    /// setListen), el pump que entrega soloCleared y cierra la toma, y dos tandas más (la segunda tras el commit que
    /// quita el bus: kListenTapClose = 20 ms de main).
    const auto changeAndRender = [](HostRig& rig, EngineLike& engine, const ListenConfig& next)
    {
        rig.host->setListen(next);
        std::vector<std::vector<float>> all;
        append(all, rig.renderAll(10));
        engine.tick();
        CHECK(engine.cleared == 1);
        for (int i = 0; i < 2; ++i)
        {
            append(all, rig.renderAll(10));
            engine.tick();
        }
        return all;
    };

    SECTION("cleared with ListenConfig{} at -20 dB: the factory level never reaches the headphones")
    {
        HostRig rig(options);
        twoChannels(rig);
        REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, -20.0f)));
        EngineLike engine{rig};
        const float level = soloOn(rig, engine);
        CHECK(level == Approx(0.25f * gainOf(-20.0f)).margin(1e-7));

        const auto all = changeAndRender(rig, engine, ListenConfig{});
        CHECK(peakOf(all[2]) <= level); // ni una muestra por encima del nivel que tenía
        CHECK(peakOf(all[3]) <= level);
        checkRampDown(all[2], level);
        checkRampDown(all[3], level);
        CHECK(notEqual(all[1], 0.25f) == 0); // ch2 en la PA, intacto
        CHECK(notEqual(all[0], 0.25f) == 0); // y ch1 también: el solo nunca pasa a la PA
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
        CHECK(rig.host->listen() == ListenConfig{}); // lo designado es lo pedido: sólo el bus viejo esperó
        CHECK(rig.host->soloRouting() == SoloRouting::InPlace);
    }
    SECTION("cleared from AFL with the fader at -12 dB: the taps never move to the pre")
    {
        HostRig rig(options);
        twoChannels(rig);
        rig.session.channels[0].gainDb = -12.0f; // el pre suena 12 dB más alto que el trim
        REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Afl, kListenDefaultLevelDb)));
        EngineLike engine{rig};
        const float level = soloOn(rig, engine);
        CHECK(level == Approx(0.25f * gainOf(-12.0f) * gainOf(kListenDefaultLevelDb)).margin(1e-7));

        const auto generation = rig.generation();
        const auto all = changeAndRender(rig, engine, ListenConfig{}); // mismo nivel (el de fábrica): sólo el punto
        CHECK(peakOf(all[2]) <= level);
        checkRampDown(all[2], level);
        checkRampDown(all[3], level);
        CHECK(rig.generation() == generation + 1); // un solo commit: el que quita el bus, no otro que mueva las tomas
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
    }
    SECTION("other outputs and level at once: the old outputs fade at the old level, the new ones get the new level")
    {
        RigOptions six = options;
        six.outputs = 6;
        HostRig rig(six);
        twoChannels(rig);
        REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, -20.0f)));
        EngineLike engine{rig};
        auto setup = simulatedOutput(audio_detail::kSimulatedDevice);
        setup.outputChannels = {1, 2, 3, 4, 5, 6};
        REQUIRE(engine.switchDevice(setup));
        const float level = soloOn(rig, engine);
        CHECK(level == Approx(0.25f * gainOf(-20.0f)).margin(1e-7));

        const auto all = changeAndRender(rig, engine, listenOn({5, 6}, ListenPoint::Pfl, 0.0f));
        CHECK(peakOf(all[2]) <= level);
        checkRampDown(all[2], level);
        checkRampDown(all[3], level);
        CHECK(peakOf(all[4]) == 0.0f); // las nuevas, nada (CA-a5)
        CHECK(peakOf(all[5]) == 0.0f);
        CHECK(notEqual(all[1], 0.25f) == 0);
        CHECK_FALSE(hasListenNodes(rig.host->graph().description()));
        // El nivel que esperaba se aplica al terminar: un solo nuevo suena por 5-6 a 0 dB.
        rig.soloed = {ChannelId{1}};
        engine.tick();
        const auto out = rig.renderAll(20);
        CHECK(out[4].back() == 0.25f);
        CHECK(out[5].back() == 0.25f);
        CHECK(out[2].back() == 0.0f);
    }
}

TEST_CASE("ws252a host: changing the output device clears the solos before the new device sounds",
          "[ws252a][host][listen][transition][device]")
{
    // CA-a5 y T4: cambiar de dispositivo de salida quita los solos aunque el nuevo tenga las salidas de escucha. El
    // aviso llega mientras el nuevo aún se abre (antes de que pueda sonar nada) y la escucha ya no está en el grafo.
    RigOptions options;
    options.outputs = 4;
    options.secondDeviceOutputs = 4;
    options.openDelayMs = 30;
    options.input = constants({0.25f, 0.25f});

    SECTION("the new device has the listen outputs")
    {
        HostRig rig(options);
        twoChannels(rig);
        REQUIRE(startWithListen(rig, listenOn({3, 4})));
        EngineLike engine{rig};
        rig.soloed = {ChannelId{1}};
        engine.tick();
        auto out = rig.renderAll(20);
        REQUIRE(out[2].back() == 0.25f);

        bool openingWhenCleared = false;
        REQUIRE(engine.switchDevice(simulatedOutput(audio_detail::kSimulatedDeviceB), &openingWhenCleared));
        CHECK(engine.cleared == 1);
        CHECK(engine.lastCause == "deviceChanged"); // WS-257: otro dispositivo de salida
        CHECK(openingWhenCleared);
        CHECK(rig.host->runtime().device->outputDevice == audio_detail::kSimulatedDeviceB);
        engine.pump();
        CHECK(rig.host->listenStatus().state == ListenState::Ok);
        out = rig.renderAll(20);
        CHECK(peakOf(out[2]) == 0.0f); // el nuevo nunca sonó con el solo
        CHECK(peakOf(out[3]) == 0.0f);
        CHECK(notEqual(out[1], 0.25f, kAfterInitialFade) == 0);
        // Un solo nuevo suena en la escucha del nuevo.
        rig.soloed = {ChannelId{1}};
        engine.tick();
        out = rig.renderAll(20);
        CHECK(out[2].back() == 0.25f);
    }
    SECTION("the new device lacks the listen outputs")
    {
        options.secondDeviceOutputs = 2;
        HostRig rig(options);
        twoChannels(rig);
        REQUIRE(startWithListen(rig, listenOn({3, 4})));
        EngineLike engine{rig};
        rig.soloed = {ChannelId{1}};
        engine.tick();
        rig.renderAll(20);
        REQUIRE(engine.switchDevice(simulatedOutput(audio_detail::kSimulatedDeviceB)));
        CHECK(engine.cleared == 1);
        CHECK(engine.lastCause == "deviceChanged"); // WS-257
        engine.pump();
        const auto status = rig.host->listenStatus();
        CHECK(status.state == ListenState::MissingChannels);
        CHECK(status.missing == std::vector<int>{3, 4});
        auto out = rig.renderAll(20);
        CHECK(notEqual(out[1], 0.25f, kAfterInitialFade) == 0); // nada pasó a la PA
        // Sin escucha disponible, un solo nuevo es el de siempre.
        rig.soloed = {ChannelId{1}};
        engine.tick();
        out = rig.renderAll(20);
        CHECK(out[1].back() == 0.0f);
    }
}

TEST_CASE("ws252a host: reopening the same device keeps the listen solos", "[ws252a][host][listen][device]")
{
    // A2 punto 3: una reapertura del MISMO dispositivo (otros canales) no cambia la disponibilidad mientras dura ni el
    // destino: los solos siguen y vuelven a sonar por la escucha al reabrir.
    RigOptions options;
    options.outputs = 4;
    options.openDelayMs = 30;
    options.input = constants({0.25f, 0.25f});
    HostRig rig(options);
    twoChannels(rig);
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    EngineLike engine{rig};
    rig.soloed = {ChannelId{1}};
    engine.tick();
    REQUIRE(rig.renderAll(20)[2].back() == 0.25f);
    auto setup = simulatedOutput(audio_detail::kSimulatedDevice);
    setup.outputChannels = {1, 2, 3, 4};
    bool sawOpening = false;
    rig.host->requestDevice(setup, [](std::optional<ErrorInfo>) {});
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    bool reopened = false;
    while (Clock::now() < deadline && !reopened)
    {
        engine.pump();
        if (rig.host->runtime().opening)
        {
            sawOpening = true;
            CHECK(rig.host->listenStatus().state == ListenState::Ok); // estable mientras se reabre
            CHECK(rig.host->soloRouting() == SoloRouting::Listen);
        }
        reopened = sawOpening && rig.running();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(reopened);
    engine.tick();
    CHECK(engine.cleared == 0);
    CHECK(rig.soloed == std::vector<ChannelId>{ChannelId{1}});
    const auto out = rig.renderAll(20);
    CHECK(out[2].back() == 0.25f);
    CHECK(notEqual(out[1], 0.25f, kAfterInitialFade) == 0);
}

TEST_CASE("ws252a host: a retired tap soloed again reopens from silence with the ramp", "[ws252a][host][listen][ramp]")
{
    // A2 punto 4. Una toma quitada sin su rampa de cierre (aquí, una sesión sustituida con el solo aún puesto) no
    // vuelve a describirse hasta que se destruye su bloque de control: así reabre desde 0 con la rampa de 10 ms, no
    // desde el valor que tenía (antes, con el bloque reutilizado, sólo quedaba el fundido de 64 muestras).
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.5f, 0.5f});
    HostRig rig(options);
    twoChannels(rig);
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    EngineLike engine{rig};
    rig.soloed = {ChannelId{1}};
    engine.tick();
    REQUIRE(rig.renderAll(20)[2].back() == 0.5f);

    rig.host->replaceSession(rig.session, rig.soloed);
    CHECK_FALSE(hasListenNodes(rig.host->graph().description())); // aplazada: su bloque aún existe
    std::vector<std::vector<float>> all;
    append(all, rig.renderAll(4));
    engine.tick(); // mantenimiento: el bloque viejo se destruye
    append(all, rig.renderAll(4));
    engine.tick(); // ahora sí se describe, callada, y se abre con la rampa
    append(all, rig.renderAll(20));
    CHECK(hasListenNodes(rig.host->graph().description()));
    // Desde el silencio hasta 0,5: la rampa entera (≈ 480 muestras), nunca un salto de más de A/240.
    std::size_t first = 0;
    while (first < all[2].size() && all[2][first] != 0.0f)
        ++first; // tras sustituir la sesión la escucha cae a 0 (fundido de salida del commit vacío)
    std::size_t begin = first;
    while (begin < all[2].size() && all[2][begin] == 0.0f)
        ++begin;
    std::size_t end = begin;
    while (end < all[2].size() && all[2][end] != 0.5f)
        ++end;
    REQUIRE(end < all[2].size());
    CHECK(end - begin >= 470);
    CHECK(maxStep(all[2], begin, end + 1) <= 0.5f * 127.0f / (64.0f * 480.0f) * 1.01f);
}

TEST_CASE("ws252a host: main is bit identical with buses sends mute and panic", "[ws252a][host][listen][pa]")
{
    // C3 de la QA de a1. Dos bancos iguales con la misma escucha; sólo uno pone solos (canal, bus, cambio de punto,
    // durante el mute de un canal y con PÁNICO). ch1: entrada 1 -> retardo de 64 -> salida 1, fader -3 dB, envío PRE a
    // ch3 a -6 dB; ch2: entrada 2 -> salida 2, envío POST a ch3 a -10 dB; ch3: bus estéreo con el TestPlugin a -6 dB ->
    // salida 1-2. La PA (1 y 2) es igual con == en todas las muestras, y no es nula.
    RigOptions options;
    options.outputs = 4;
    options.input = [](int channel, std::int64_t sample)
    { return static_cast<float>(sample % 997 + 1) * 0.0004f * static_cast<float>(channel); };
    HostRig reference(options);
    HostRig rig(options);
    for (HostRig* r : {&reference, &rig})
    {
        auto ch1 = channel(1, {1}, {1}, {1});
        ch1.gainDb = -3.0f;
        ch1.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{3}, PluginId{}, true, -6.0f, false});
        auto ch2 = channel(2, {2}, {2});
        ch2.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 2), ChannelId{3}, PluginId{}, false, -10.0f, false});
        auto bus = channel(3, {}, {1, 2}, {2});
        bus.kind = ChannelKind::Bus;
        r->session.channels = {ch1, ch2, bus};
        r->session.plugins = {pluginModel(1, fakeRef(kFakeDelay64)), pluginModel(2, testPluginRef())};
        r->session.nextId = {4, 3, 3, 1};
        REQUIRE(startWithListen(*r, listenOn({3, 4}, ListenPoint::Pfl, -10.0f)));
        REQUIRE(r->apply(ParamSet{PluginId{2}, ParamId{1001}, testGainNormalized(-6.0f)}).ok());
    }
    REQUIRE(rig.sim->samplePosition() == reference.sim->samplePosition());
    EngineLike engine{rig};
    std::vector<std::vector<float>> expectedAll;
    std::vector<std::vector<float>> gotAll;
    std::vector<std::vector<float>> listenWhileSoloed;
    const auto both = [&](const std::function<void(HostRig&)>& action) // la misma acción en los dos, mismo bloque
    {
        action(reference);
        action(rig);
    };
    const auto window = [&](int blocks)
    {
        reference.tick();
        engine.tick();
        append(expectedAll, reference.renderAll(blocks));
        const auto got = rig.renderAll(blocks);
        append(gotAll, got);
        return got;
    };
    const auto mute = [](bool on)
    {
        return [on](HostRig& r)
        {
            ChannelSet set;
            set.channelId = ChannelId{2};
            set.mute = on;
            REQUIRE(r.apply(set).ok());
        };
    };

    (void)window(10);
    rig.soloed = {ChannelId{1}};
    (void)window(20);
    rig.soloed = {ChannelId{1}, ChannelId{3}}; // el bus en solo, con sus envíos pre y post
    append(listenWhileSoloed, window(20));
    both(mute(true)); // ch2 en mute durante el solo: su envío post calla en el bus de los dos bancos
    (void)window(20);
    both([](HostRig& r) { r.host->setPanic(true); });
    rig.soloed = {ChannelId{2}, ChannelId{3}}; // cambio de solos con PÁNICO
    (void)window(30);
    both([](HostRig& r) { r.host->setPanic(false); });
    (void)window(20);
    rig.host->setListen(listenOn({3, 4}, ListenPoint::Afl, -10.0f)); // cambio de punto (sólo la escucha)
    (void)window(20);
    both(mute(false));
    rig.soloed.clear();
    (void)window(20);
    (void)window(10);

    for (std::size_t c = 0; c < 2; ++c)
    {
        REQUIRE(gotAll[c].size() == expectedAll[c].size());
        std::size_t mismatches = 0;
        for (std::size_t i = 0; i < gotAll[c].size(); ++i)
            mismatches += gotAll[c][i] != expectedAll[c][i] ? 1 : 0;
        INFO("salida de la PA " << c + 1);
        CHECK(mismatches == 0);
        CHECK(peakOf(expectedAll[c]) > 0.05f); // la PA no es nula
    }
    CHECK(peakOf(listenWhileSoloed[2]) > 0.05f); // y la escucha sí sonó
    CHECK(peakOf(expectedAll[2]) == 0.0f);
}

TEST_CASE("ws252a host: tolerant commit with the listen designated", "[ws252a][host][listen][tolerant]")
{
    // C5 de la QA de a1. Una sesión con un canal que no compila (ch2: tres entradas, ancho 3) se carga canal a canal
    // (tolerantCommit). Con la escucha designada y ch1 en solo, la sustitución de la sesión vuelve a pasar por ahí: el
    // bus de escucha no se prueba como canal (nunca sale «rechazado»), la toma de ch1 suena, ch2 queda en silencio con
    // su aviso, y el solo de ch2 (rechazado) no tiene toma ni provoca recompilaciones en bucle.
    RigOptions options;
    options.outputs = 4;
    options.input = constants({0.25f, 0.5f});
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}), channel(2, {1, 2, 2}, {2})};
    rig.session.nextId = {3, 1, 1, 1};
    REQUIRE(startWithListen(rig, listenOn({3, 4})));
    CHECK(rig.hasNotice("audio.channelRejected"));
    EngineLike engine{rig};
    rig.soloed = {ChannelId{1}};
    rig.notices.clear();
    rig.host->replaceSession(rig.session, rig.soloed); // con el solo puesto: commit tolerante con la escucha
    for (int i = 0; i < 3; ++i)
    {
        rig.renderAll(4);
        engine.tick();
    }
    const auto& description = rig.host->graph().description();
    CHECK(hasListenNodes(description));
    CHECK(std::any_of(description.nodes.begin(), description.nodes.end(),
                      [](const NodeDesc& n) { return n.id == listenTapId(ChannelId{1}); }));
    const auto rejected = std::count_if(rig.notices.begin(), rig.notices.end(),
                                        [](const Notice& n) { return n.code == "audio.channelRejected"; });
    CHECK(rejected == 1);
    CHECK(std::none_of(rig.notices.begin(), rig.notices.end(), [](const Notice& n)
                       { return n.message.find(toString(kListenChannelId)) != std::string::npos; }));
    auto out = rig.renderAll(20);
    CHECK(out[2].back() == 0.25f);
    CHECK(out[0].back() == 0.25f);
    CHECK(out[1].back() == 0.0f); // ch2 no compila: en silencio

    // El solo del canal rechazado: sin toma y sin recompilar una y otra vez.
    rig.soloed = {ChannelId{1}, ChannelId{2}};
    engine.tick();
    const auto generation = rig.generation();
    for (int i = 0; i < 5; ++i)
    {
        rig.renderAll(2);
        engine.tick();
    }
    CHECK(rig.generation() == generation);
    CHECK(std::none_of(rig.host->graph().description().nodes.begin(), rig.host->graph().description().nodes.end(),
                       [](const NodeDesc& n) { return n.id == listenTapId(ChannelId{2}); }));
    out = rig.renderAll(10);
    CHECK(out[2].back() == 0.25f);
}

TEST_CASE("ws252a host: demo of availability and transitions for 08-funcionamiento", "[.][ws252a2-demo]")
{
    // 08-funcionamiento de a2: el AudioHost real en proceso con el dispositivo SIMULADO (A con 4 salidas; B, otro
    // dispositivo de salida con 4). ch1 (0,1) y ch2 (0,2) por la PA 1-2; escucha en 3-4 a -10 dB. Como EngineImpl, los
    // solos se vacían al recibir soloCleared (y EngineImpl avisa `solo.cleared`).
    RigOptions options;
    options.outputs = 4;
    options.secondDeviceOutputs = 4;
    options.input = constants({0.1f, 0.2f});
    HostRig rig(options);
    twoChannels(rig);
    REQUIRE(startWithListen(rig, listenOn({3, 4}, ListenPoint::Pfl, -10.0f)));
    EngineLike engine{rig};
    const auto show = [&](const char* step)
    {
        for (int i = 0; i < 3; ++i)
        {
            rig.renderAll(10);
            engine.tick();
        }
        const auto out = rig.renderAll(10);
        const auto status = rig.host->listenStatus();
        std::string overlapping;
        for (const auto id : status.overlapping)
            overlapping += (overlapping.empty() ? "" : " ") + toString(id);
        std::printf("[08] %-46s disp. %-28s escucha %-15s solos por %-7s solos [%s]%s%s  Sal1 %.6f Sal2 %.6f Sal3 %.6f "
                    "Sal4 %.6f\n",
                    step, rig.host->runtime().device ? rig.host->runtime().device->outputDevice.c_str() : "-",
                    toString(status.state), toString(rig.host->soloRouting()),
                    rig.soloed.empty() ? "" : (rig.soloed.size() == 1 ? toString(rig.soloed[0]).c_str() : "varios"),
                    overlapping.empty() ? "" : "  solapa con ", overlapping.c_str(), peakOf(out[0]), peakOf(out[1]),
                    peakOf(out[2]), peakOf(out[3]));
    };
    const auto cleared = [&](int before)
    {
        if (engine.cleared != before)
            std::printf("[08]   -> soloCleared = \"%s\": EngineImpl vacía los solos y avisa solo.cleared (WS-257: el "
                        "texto dice la causa)\n",
                        engine.lastCause.c_str());
    };
    std::printf("[08] -10 dB = x%.6f: ch1 por la escucha = %.6f\n", gainOf(-10.0f), 0.1f * gainOf(-10.0f));
    show("1. escucha 3-4 designada, sin solos");
    rig.soloed = {ChannelId{1}};
    show("2. solo de ch1 (PFL)");

    int before = engine.cleared;
    REQUIRE(engine.switchDevice(simulatedOutput(audio_detail::kSimulatedDeviceB)));
    cleared(before);
    show("3. cambio de dispositivo de salida a B");
    rig.soloed = {ChannelId{1}};
    show("4. solo de ch1 otra vez (en B)");

    before = engine.cleared;
    ChannelSet set;
    set.channelId = ChannelId{2};
    set.out = std::vector<int>{3};
    REQUIRE(rig.apply(set).ok());
    engine.pump();
    cleared(before);
    show("5. ch2 pasa a la Sal 3: solape con la escucha");
    rig.soloed = {ChannelId{1}};
    show("6. solo de ch1 con el solape (en la PA)");

    before = engine.cleared;
    set.out = std::vector<int>{1, 2};
    REQUIRE(rig.apply(set).ok());
    engine.pump();
    cleared(before);
    show("7. ch2 vuelve a la Sal 1-2: escucha disponible");
    rig.soloed = {ChannelId{1}};
    show("8. solo de ch1 (por la escucha otra vez)");

    before = engine.cleared;
    REQUIRE(engine.switchDevice(simulatedOutput(audio_detail::kSimulatedDevice)));
    cleared(before);
    show("9. vuelta al dispositivo A");
    std::fflush(stdout);
}
