// WS-211 (a) · ADR-0017 en el motor: AudioHost empuja la ganancia de entrada de cada canal al grafo al cargar la
// sesión, cuando cambia en el modelo y para los canales nuevos, sin recompilar, y la conserva tras un commit (añadir un
// plugin). Los snapshots ni la guardan ni la recuerdan (P1 de WS-211, recomendación aplicada). AudioHost (rol motor)
// con el dispositivo simulado en modo manual; sin hardware ni ventanas. WS-215 retiró la ganancia de salida de la
// cadena y su medidor ChainOutput: estos tests miran ahora la salida en ChannelPost. La demostración [.][ws211a-demo]
// imprime las medidas de 08-funcionamiento. Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <numbers>
#include <string>
#include <tuple>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
/// 20·log10(2): duplica (+6 dB) o reduce a la mitad (−6 dB).
constexpr float kDouble = 6.0205999f;

std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

std::vector<std::string> keysOf(const nlohmann::ordered_json& object)
{
    std::vector<std::string> keys;
    for (auto it = object.begin(); it != object.end(); ++it)
        keys.push_back(it.key());
    return keys;
}

std::optional<ChannelStageControl> stageOf(HostRig& rig, std::uint32_t channel)
{
    for (const auto& stage : rig.graphImpl().controls().stages)
        if (stage.channel == ChannelId{channel})
            return stage;
    return std::nullopt;
}

void sync(HostRig& rig)
{
    rig.host->syncControls(rig.session, rig.soloed);
}
} // namespace

TEST_CASE("host: stage gains reach the audio on load on change and after a commit", "[ws211a][host]")
{
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1});
    ch1.inputGainDb = kDouble; // +6 de entrada
    auto ch2 = channel(2, {2}, {2});
    rig.session.channels = {ch1, ch2};
    rig.session.nextId = {3, 1, 1, 1};
    REQUIRE(rig.start());

    // Al cargar: el canal nace con su valor (sin rampa desde 0 dB).
    auto out = rig.renderAll(10);
    CHECK(out[0].back() == Approx(0.5f).epsilon(1e-5));
    CHECK(out[1].back() == 0.25f);
    const auto* block = rig.graphImpl().stageBlock(ChannelId{1});
    REQUIRE(block != nullptr);
    CHECK(block->input.ramp.steady());
    REQUIRE(stageOf(rig, 1).has_value());
    CHECK(stageOf(rig, 1)->inputGainDb == kDouble);
    CHECK(stageOf(rig, 2)->inputGainDb == 0.0f);

    // Medidores del motor (plan B de ADR-0017): el ChannelInput de un canal con entradas físicas lo compone main con
    // el medidor de la entrada física × su ganancia; el grafo lo publica sin carril (WS-215). Medición de las etapas
    // bajo demanda: apagada (por defecto), sale «sin dato».
    CHECK_FALSE(rig.host->stageMeters());
    rig.render(30);
    const auto off = rig.tick(40).meters;
    REQUIRE(off.has_value());
    std::size_t noData = 0;
    for (const auto& r : off->readings)
        if (r.key.point == kMeterPointChannelInput)
        {
            CHECK_FALSE(hasMeterData(r));
            CHECK(r.rms == kMeterNoData);
            ++noData;
        }
    CHECK(noData == 2); // ChannelInput de ch1 y ch2 (mono)
    rig.host->setStageMeters(true);
    // QA H5: recién encendida y sin un bloque medido, también el ChannelInput que compone main sale «sin dato».
    const auto fresh = rig.tick(40).meters;
    REQUIRE(fresh.has_value());
    std::size_t freshNoData = 0;
    for (const auto& r : fresh->readings)
        if (r.key.point == kMeterPointChannelInput)
        {
            CHECK_FALSE(hasMeterData(r));
            ++freshNoData;
        }
    CHECK(freshNoData == 2);
    rig.render(30);
    const auto frame = rig.tick(40).meters;
    REQUIRE(frame.has_value());
    const auto peakIn = [&frame](MeterPoint point, std::uint32_t owner)
    {
        float peak = -1.0f;
        for (const auto& r : frame->readings)
            if (r.key.point == point && r.key.owner == owner && r.key.lane == 0)
                peak = r.peak;
        return peak;
    };
    CHECK(peakIn(MeterPoint::PhysicalInput, 1) == Approx(0.25f).epsilon(1e-6));
    CHECK(peakIn(kMeterPointChannelInput, 1) == Approx(0.5f).epsilon(1e-5)); // +6 dB sobre la entrada física
    CHECK(peakIn(kMeterPointChannelInput, 2) == Approx(0.25f).epsilon(1e-6));
    CHECK(peakIn(MeterPoint::ChannelPost, 1) == Approx(0.5f).epsilon(1e-5));
    CHECK(peakIn(MeterPoint::ChannelPost, 2) == Approx(0.25f).epsilon(1e-6));
    CHECK(peakIn(MeterPoint::RetiredChainOutput, 1) == -1.0f); // WS-215: ningún punto de la salida de la cadena
    // El grafo no lo mide: su punto de una entrada física sale con 0 (con dato); el valor lo pone el motor.
    std::vector<MeterReading> graphReadings(rig.graphImpl().meters().meterCount());
    rig.graphImpl().meters().readMeters(graphReadings);
    std::size_t graphInputs = 0;
    for (const auto& r : graphReadings)
        if (r.key.point == kMeterPointChannelInput)
        {
            CHECK(r.peak == 0.0f);
            CHECK(r.rms == 0.0f);
            ++graphInputs;
        }
    CHECK(graphInputs == 2);

    // Cambia en el modelo (lo que hace `channel.set`): llega con la rampa y sin recompilar.
    const auto generation = rig.generation();
    rig.session.channels[0].inputGainDb = 0.0f;
    sync(rig);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    // De 0,5 a 0,25 en la rampa de 10 ms: el salto por muestra no pasa de 0,25 · |Δ ganancia| / 480 = 0,25 / 480.
    CHECK(maxStep(out[0], 0, out[0].size()) <= 0.25f / 480.0f * 1.01f);
    CHECK(rig.generation() == generation);
    CHECK(stageOf(rig, 1)->inputGainDb == 0.0f);

    // Un commit (añadir un plugin a ch1) no la toca: el grafo nuevo hereda el bloque.
    rig.session.channels[0].inputGainDb = -kDouble;
    sync(rig);
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, fakeRef(kFakeDelay64)}).ok());
    out = rig.renderAll(30);
    CHECK(rig.generation() != generation);
    CHECK(rig.graphImpl().stageBlock(ChannelId{1}) == block);
    CHECK(out[0].back() == Approx(0.125f).epsilon(1e-5));
    CHECK(out[1].back() == 0.25f);

    // Otra sesión con los mismos ids: todo se vuelve a empujar (y lo que vale 0 vuelve a 0).
    SessionModel next = rig.session;
    next.channels[0].inputGainDb = 0.0f;
    next.channels[1].inputGainDb = -kDouble;
    rig.session = next;
    rig.host->replaceSession(rig.session, rig.soloed);
    out = rig.renderAll(30);
    CHECK(out[0].back() == 0.25f); // 0 dB: la entrada bit a bit (retrasada por el plugin)
    CHECK(out[1].back() == Approx(0.125f).epsilon(1e-5));
    CHECK(stageOf(rig, 1)->inputGainDb == 0.0f);
    CHECK(stageOf(rig, 2)->inputGainDb == -kDouble);
}

TEST_CASE("host: snapshots neither store nor recall stage gains", "[ws211a][host][snapshot]")
{
    // P1 (recomendación aplicada): la ganancia de entrada es de la prueba de sonido; un cue no la cambia.
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    auto ch1 = channel(1, {1}, {1});
    ch1.inputGainDb = kDouble;
    rig.session.channels = {ch1};
    rig.session.nextId = {2, 1, 1, 1};
    REQUIRE(rig.start());
    rig.renderAll(10);

    REQUIRE(rig.apply(SnapshotSave{"Canción 1"}).ok());
    REQUIRE(rig.session.snapshots.size() == 1);
    const SnapshotId cue = rig.session.snapshots[0].id;
    const auto saved = nlohmann::ordered_json::parse(serializeSession(rig.session));
    CHECK(keysOf(saved["snapshots"][0]["channels"]["ch1"]) == std::vector<std::string>{"gainDb", "mute"});
    CHECK(saved["channels"][0]["inputGainDb"].get<float>() == kDouble); // la sesión sí la guarda

    rig.session.channels[0].inputGainDb = 0.0f;
    sync(rig);
    auto out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    REQUIRE(rig.apply(SnapshotRecall{cue}).ok());
    CHECK(rig.session.channels[0].inputGainDb == 0.0f);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    CHECK(stageOf(rig, 1)->inputGainDb == 0.0f);
}

namespace
{
struct DemoLevels
{
    float channelIn = 0.0f;
    float pluginOut = 0.0f;
    float channelPost = 0.0f;
    float busPre = 0.0f;
    float busPost = 0.0f;
};

double dbfs(float x)
{
    return x <= 1e-9f ? -999.0 : 20.0 * std::log10(static_cast<double>(x));
}

/// Deja acabar la rampa (20 bloques: 1280 muestras > 480), descarta los picos de hasta ahora, procesa `blocks` bloques
/// del simulado y lee los medidores del motor (picos desde la lectura anterior).
DemoLevels measure(HostRig& rig, int blocks)
{
    rig.renderAll(20);
    rig.tick(40);
    rig.renderAll(blocks);
    const auto result = rig.tick(40);
    DemoLevels levels;
    if (!result.meters)
        return levels;
    for (const auto& r : result.meters->readings)
    {
        if (r.key.lane != 0)
            continue;
        if (r.key.point == kMeterPointChannelInput && r.key.owner == 1)
            levels.channelIn = r.peak;
        else if (r.key.point == MeterPoint::PluginOutput && r.key.owner == 1)
            levels.pluginOut = r.peak;
        else if (r.key.point == MeterPoint::ChannelPost && r.key.owner == 1)
            levels.channelPost = r.peak;
        else if (r.key.point == MeterPoint::ChannelPost && r.key.owner == 2)
            levels.busPre = r.peak;
        else if (r.key.point == MeterPoint::ChannelPost && r.key.owner == 3)
            levels.busPost = r.peak;
    }
    return levels;
}

void printLevels(const char* label, const DemoLevels& l, const DemoLevels& ref)
{
    const auto cell = [](float v, float r)
    {
        char text[32];
        std::snprintf(text, sizeof(text), "%6.2f (%+5.2f)", dbfs(v), dbfs(v) - dbfs(r));
        return std::string(text);
    };
    std::printf("%-34s | %-15s | %-16s | %-15s | %-15s | %-15s\n", label, cell(l.channelIn, ref.channelIn).c_str(),
                cell(l.pluginOut, ref.pluginOut).c_str(), cell(l.channelPost, ref.channelPost).c_str(),
                cell(l.busPre, ref.busPre).c_str(), cell(l.busPost, ref.busPost).c_str());
}
} // namespace

TEST_CASE("demo: stage gains with the simulated device", "[.][ws211a-demo]")
{
    // 08-funcionamiento (parte a): AudioHost real con el dispositivo SIMULADO (sin hardware). Voz (entrada 1, seno de
    // 220 Hz a −12 dBFS) -> pl1 (FakePlugin del formato de prueba: retardo puro de 64 muestras, ganancia 1) ->
    // fader -> salida 1; envío pre-fader al bus «Monitor» (salida 2) y post-fader al bus «Reverb» (salida 3).
    float amplitude = 0.25f;
    RigOptions options;
    options.inputs = 1;
    options.outputs = 3;
    options.input = [&amplitude](int, std::int64_t sample)
    {
        return amplitude *
               static_cast<float>(std::sin(2.0 * std::numbers::pi * 220.0 * static_cast<double>(sample) / 48000.0));
    };
    HostRig rig(options);
    auto voz = channel(1, {1}, {1}, {1});
    voz.name = "Voz";
    voz.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, true, 0.0f, false});
    voz.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 2), ChannelId{3}, PluginId{}, false, 0.0f, false});
    auto monitor = channel(2, {}, {2});
    monitor.name = "Monitor";
    monitor.kind = ChannelKind::Bus;
    monitor.busWidth = 1;
    auto reverb = channel(3, {}, {3});
    reverb.name = "Reverb";
    reverb.kind = ChannelKind::Bus;
    reverb.busWidth = 1;
    rig.session.channels = {voz, monitor, reverb};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    rig.session.nextId = {4, 2, 1, 3};
    REQUIRE(rig.start());
    rig.host->setStageMeters(true); // medición de etapas bajo demanda (la parte b la conecta a la suscripción)
    rig.renderAll(20);

    std::printf(
        "\n=== WS-211 (a): ganancia de entrada, AudioHost con el dispositivo simulado (WS-215: sin la de salida "
        "de la cadena) ===\n");
    std::printf(
        "Voz: seno de 220 Hz a −12 dBFS -> pl1 (retardo puro, ganancia 1) -> fader -> salida 1; envío PRE-fader al\n");
    std::printf(
        "bus Monitor (salida 2) y POST-fader al bus Reverb (salida 3). Picos de los medidores del motor (lane 0) en\n");
    std::printf("dBFS y, entre paréntesis, la diferencia con la referencia (todo a 0 dB).\n\n");
    std::printf("%-34s | %-15s | %-16s | %-15s | %-15s | %-15s\n", "paso", "ChannelInput", "PluginOutput pl1",
                "ChannelPost Voz", "Monitor (pre)", "Reverb (post)");
    const DemoLevels ref = measure(rig, 40);
    printLevels("0. referencia: todo a 0 dB", ref, ref);

    const auto set = [&rig](float inputDb, float faderDb)
    {
        rig.session.channels[0].inputGainDb = inputDb;
        rig.session.channels[0].gainDb = faderDb;
        rig.host->syncControls(rig.session, rig.soloed);
    };
    const auto generation = rig.generation();
    set(6.0f, 0.0f);
    const DemoLevels in6 = measure(rig, 40);
    printLevels("1. entrada +6 dB", in6, ref);
    set(0.0f, -6.0f);
    const DemoLevels fader6 = measure(rig, 40);
    printLevels("2. fader -6 dB", fader6, ref);
    set(6.0f, -6.0f);
    const DemoLevels both = measure(rig, 40);
    printLevels("3. entrada +6 dB y fader -6 dB", both, ref);
    set(0.0f, 0.0f);
    const DemoLevels back = measure(rig, 40);
    printLevels("4. todo a 0 dB otra vez", back, ref);
    std::printf("\ngeneración del grafo antes %llu, después %llu (cambiar las ganancias no recompila)\n",
                static_cast<unsigned long long>(generation), static_cast<unsigned long long>(rig.generation()));
    CHECK(rig.generation() == generation);
    CHECK(dbfs(in6.pluginOut) - dbfs(ref.pluginOut) == Approx(6.0).margin(0.05));
    CHECK(dbfs(in6.busPre) - dbfs(ref.busPre) == Approx(6.0).margin(0.05));
    CHECK(dbfs(fader6.channelPost) - dbfs(ref.channelPost) == Approx(-6.0).margin(0.05));
    CHECK(dbfs(fader6.busPre) - dbfs(ref.busPre) == Approx(0.0).margin(0.05));
    CHECK(dbfs(fader6.busPost) - dbfs(ref.busPost) == Approx(-6.0).margin(0.05));
    CHECK(dbfs(both.busPost) - dbfs(ref.busPost) == Approx(0.0).margin(0.05));

    // Sin clics: de −24 a +12 dB (y vuelta) con el seno a −40 dBFS; mayor salto entre muestras consecutivas de la
    // salida 1 durante la rampa frente al de la propia señal y al que daría un cambio sin rampa.
    std::printf("\n--- Sin clics: mayor salto entre muestras de la salida 1 (seno de 220 Hz a −40 dBFS) ---\n");
    amplitude = 0.01f;
    for (const auto& [label, from, to] : std::vector<std::tuple<const char*, float, float>>{
             {"entrada -24 -> +12 dB", -24.0f, 12.0f}, {"entrada +12 -> -24 dB", 12.0f, -24.0f}})
    {
        set(from, 0.0f);
        rig.renderAll(20);
        set(to, 0.0f);
        const auto out = rig.renderAll(20);
        const double g0 = std::pow(10.0, from / 20.0);
        const double g1 = std::pow(10.0, to / 20.0);
        const double natural = 0.01 * std::max(g0, g1) * 2.0 * std::numbers::pi * 220.0 / 48000.0;
        const double rampBound = natural + 0.01 * std::fabs(g1 - g0) / 480.0;
        float rampStep = 0.0f;
        float settledStep = 0.0f;
        for (std::size_t i = 1; i < out[0].size(); ++i)
        {
            const float d = std::fabs(out[0][i] - out[0][i - 1]);
            if (i < 640) // la rampa (480 muestras), y 64 más por el retardo de pl1
                rampStep = std::max(rampStep, d);
            else
                settledStep = std::max(settledStep, d);
        }
        float peakEnd = 0.0f; // pico del último periodo del seno (218 muestras): el nivel final
        for (std::size_t i = out[0].size() - 218; i < out[0].size(); ++i)
            peakEnd = std::max(peakEnd, std::fabs(out[0][i]));
        // Un cambio sin rampa saltaría |x|·|g1 − g0| en un pico del seno.
        const double jump = 0.01 * std::fabs(g1 - g0);
        std::printf("%-22s: salto máx. durante la rampa %.6f (cota señal + rampa %.6f); después %.6f; sin rampa "
                    "saltaría hasta %.6f (%.0f veces más); pico final %.4f (%.1f dBFS)\n",
                    label, rampStep, rampBound, settledStep, jump,
                    jump / std::max(static_cast<double>(rampStep), 1e-12), peakEnd, dbfs(peakEnd));
        CHECK(rampStep <= rampBound * 1.01);
    }
    set(0.0f, 0.0f);
}

TEST_CASE("demo: stage meters on demand through the engine", "[.][ws211a-indicator]")
{
    // 10-indicador (parte a): la medición de las etapas bajo demanda vista desde los medidores del motor (AudioHost +
    // dispositivo SIMULADO). Voz (entrada 1 a 0,25 constante, ganancia de entrada −6 dB) con un envío pre-fader al bus
    // mono «Monitor». Se lee el cuadro de medidores del pump en cada paso; «sin dato» = kMeterNoData (−1).
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    auto voz = channel(1, {1}, {1});
    voz.inputGainDb = -kDouble;
    voz.sends.push_back(SendModel{makeNodeId(NodeSpace::Host, 1), ChannelId{2}, PluginId{}, true, 0.0f, false});
    auto monitor = channel(2, {}, {2});
    monitor.kind = ChannelKind::Bus;
    monitor.busWidth = 1;
    rig.session.channels = {voz, monitor};
    rig.session.nextId = {3, 1, 1, 2};
    REQUIRE(rig.start());
    rig.renderAll(20);
    rig.tick(40);

    const auto show = [&rig](const char* title, int blocks)
    {
        std::vector<float> out;
        if (blocks > 0)
            out = rig.render(blocks);
        const auto frame = rig.tick(40).meters;
        REQUIRE(frame.has_value());
        std::printf("\n-- %s (bloques procesados desde la lectura anterior: %d; medición de etapas %s) --\n", title,
                    blocks, rig.host->stageMeters() ? "ENCENDIDA" : "apagada");
        const auto cell = [](const MeterReading& r)
        {
            char text[64];
            if (!hasMeterData(r))
                std::snprintf(text, sizeof(text), "sin dato (peak %.0f, rms %.0f)", r.peak, r.rms);
            else
                std::snprintf(text, sizeof(text), "peak %.6f rms %.6f", r.peak, r.rms);
            return std::string(text);
        };
        for (const auto& [point, owner, name] : std::vector<std::tuple<MeterPoint, std::uint32_t, const char*>>{
                 {MeterPoint::PhysicalInput, 1, "PhysicalInput 1"},
                 {kMeterPointChannelInput, 1, "ChannelInput Voz (main)"},
                 {MeterPoint::ChannelPost, 1, "ChannelPost Voz"},
                 {kMeterPointChannelInput, 2, "ChannelInput Monitor"},
                 {MeterPoint::ChannelPost, 2, "ChannelPost Monitor"}})
            for (const auto& r : frame->readings)
                if (r.key.point == point && r.key.owner == owner && r.key.lane == 0)
                    std::printf("  %-26s %s\n", name, cell(r).c_str());
        if (!out.empty())
            std::printf("  salida 1: primera muestra %.6f, última %.6f\n", out.front(), out.back());
    };
    show("por defecto", 30);
    rig.host->setStageMeters(true);
    show("recién encendida, sin bloques", 0);
    show("encendida, tras 1 bloque", 1);
    show("encendida, tras 30 bloques", 30);
    rig.host->setStageMeters(false);
    show("recién apagada, sin bloques", 0);
    show("apagada, tras 30 bloques", 30);
    CHECK_FALSE(rig.host->stageMeters());
}
