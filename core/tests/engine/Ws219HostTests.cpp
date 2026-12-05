// WS-219 b1 · ADR-0018 en el motor: AudioHost::setInputListen/clearInputListen/inputListenKind llegan al grafo sin
// recompilar ni tocar la sesión, sobreviven a un commit y replaceSession() los quita. Filas del anexo A que dependen
// del motor: el solo de otro canal (mute efectivo de AudioHost) y el plugin ausente en forma lineal. La demostración
// [.][ws219b1-demo] es el 08-funcionamiento de b1: render determinista de 3 s con el dispositivo SIMULADO (escucha de
// 1,0 a 2,0 s), niveles RMS cada 100 ms, mayor salto entre muestras, CSV y WAV. Sin hardware ni ventanas. Nombres de
// TEST_CASE en ASCII.

#include "Ws056Support.h"
#include "backlinedsp/session/SessionIo.h"
#include "graph/GainRange.h"
#include "graph/HostControls.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;
using Catch::Approx;

namespace
{
std::function<float(int, std::int64_t)> constant(float value)
{
    return [value](int, std::int64_t) { return value; };
}

/// Muestras de out[from..] distintas de input(channel, start + i).
std::size_t mismatches(const std::vector<float>& out, int channel, std::int64_t start, std::size_t from,
                       const std::function<float(int, std::int64_t)>& input)
{
    std::size_t bad = 0;
    for (std::size_t i = from; i < out.size(); ++i)
        if (out[i] != input(channel, start + static_cast<std::int64_t>(i)))
            ++bad;
    return bad;
}
} // namespace

TEST_CASE("ws219 host listen reaches the graph and replaceSession clears it", "[ws219b1][host][listen]")
{
    // ch1: entrada 1 (0,25) -> TestPlugin a −12 dB -> salida 1; ch2: entrada 2 -> salida 2, sin plugins.
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    auto out = rig.renderAll(20);
    const float processed = out[0].back();
    CHECK(processed == Approx(0.25f * std::pow(10.0f, -12.0f / 20.0f)).margin(1e-4));
    CHECK(rig.host->inputListenKind(ChannelId{1}) == InputListenKind::Dry);
    CHECK(rig.host->inputListenKind(ChannelId{2}) == InputListenKind::Unchanged);
    CHECK(rig.host->inputListenKind(ChannelId{9}) == InputListenKind::Unchanged);
    const auto generation = rig.generation();
    const std::string saved = serializeSession(rig.session);

    // Pulsar: el seco (entrada a 0 dB, sin la cadena) sin recompilar ni tocar la sesión.
    rig.host->setInputListen(ChannelId{1}, true);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    CHECK(out[1].back() == 0.25f);
    CHECK(rig.generation() == generation);
    CHECK(serializeSession(rig.session) == saved);
    CHECK(rig.graphImpl().inputListen(ChannelId{1}));

    // Un commit (plugin.load en ch2) no la quita; ch2 gana su cruce sin escucha.
    REQUIRE(rig.apply(PluginLoad{ChannelId{2}, std::nullopt, fakeRef(kFakeDelay64)}).ok());
    out = rig.renderAll(30);
    CHECK(rig.generation() != generation);
    CHECK(out[0].back() == 0.25f);
    CHECK(rig.host->inputListenKind(ChannelId{2}) == InputListenKind::Dry);
    REQUIRE(rig.graphImpl().panicBlock(ChannelId{2}) != nullptr);
    CHECK_FALSE(rig.graphImpl().panicBlock(ChannelId{2})->inputListen.load());

    // replaceSession() (session.load/new) la quita: la sesión nueva reutiliza los ids.
    rig.host->replaceSession(rig.session, rig.soloed);
    CHECK_FALSE(rig.graphImpl().inputListen(ChannelId{1}));
    CHECK(rig.graphImpl().inputListenCount() == 0);
    out = rig.renderAll(30);
    CHECK(out[0].back() == Approx(processed).margin(1e-4));

    // clearInputListen() también.
    rig.host->setInputListen(ChannelId{1}, true);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    rig.host->clearInputListen();
    out = rig.renderAll(20);
    CHECK(out[0].back() == Approx(processed).margin(1e-4));
    CHECK(rig.graphImpl().inputListenCount() == 0);
}

TEST_CASE("ws219 host annex A solo of another channel keeps it silent", "[ws219b1][host][listen][annexA]")
{
    // ch1 (entrada 1 a 0,25) -> pl1 (retardo puro de 64) -> salida 1; ch2 -> salida 2. Escuchando ch1 con ch2 en solo,
    // ch1 calla (el solo es el mute efectivo que calcula AudioHost, después del cruce). La escucha no hace solo.
    RigOptions options;
    options.input = constant(0.25f);
    HostRig rig(options);
    rig.session.channels = {channel(1, {1}, {1}, {1}), channel(2, {2}, {2})};
    rig.session.plugins = {pluginModel(1, fakeRef(kFakeDelay64))};
    rig.session.nextId = {3, 2, 1, 1};
    REQUIRE(rig.start());
    rig.host->setInputListen(ChannelId{1}, true);
    auto out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
    CHECK(out[1].back() == 0.25f);

    rig.soloed = {ChannelId{2}};
    rig.host->syncControls(rig.session, rig.soloed);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.0f);
    CHECK(out[1].back() == 0.25f);
    CHECK(rig.graphImpl().inputListen(ChannelId{1}));

    rig.soloed.clear();
    rig.host->syncControls(rig.session, rig.soloed);
    out = rig.renderAll(20);
    CHECK(out[0].back() == 0.25f);
}

TEST_CASE("ws219 host annex A missing plugin in linear form is bit exact", "[ws219b1][host][listen][annexA]")
{
    // ch1 en forma lineal con un plugin que no está en el catálogo (faltante: suena en seco, sin nodo). Su pre no tiene
    // cruce: escuchar no cambia nada, bit a bit.
    HostRig rig;
    PluginRef ghost{PluginFormatId::Vst3, "ws.not.installed", "Fantasma", "Nadie", "1.0", ""};
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, ghost)};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.session.plugins[0].missing);
    CHECK(rig.host->inputListenKind(ChannelId{1}) == InputListenKind::Unchanged);
    CHECK(rig.graphImpl().panicBlock(ChannelId{1}) == nullptr);
    const auto start = rig.sim->samplePosition();
    rig.host->setInputListen(ChannelId{1}, true);
    const auto out = rig.render(10);
    CHECK(mismatches(out, 1, start, 64, rampInput) == 0);
    rig.host->setInputListen(ChannelId{1}, false);
}

// --- b1-CA9 · funcionamiento ----------------------------------------------------------------------------------------

namespace
{
/// Texto de la variable de entorno `name` (vacío si no existe). Sin getenv, que MSVC marca como inseguro.
std::string envText(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    std::string result;
    if (_dupenv_s(&value, &length, name) == 0 && value != nullptr)
        result = value;
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
#endif
}

double dbfs(double x)
{
    return x <= 1e-12 ? -999.0 : 20.0 * std::log10(x);
}

/// WAV IEEE float de 32 bits, 48 kHz, con `channels` canales intercalados.
void writeWav(const std::filesystem::path& path, const std::vector<std::vector<float>>& channels)
{
    const auto numChannels = static_cast<std::uint16_t>(channels.size());
    const auto frames = static_cast<std::uint32_t>(channels.empty() ? 0 : channels[0].size());
    const std::uint32_t rate = 48000;
    const std::uint32_t dataBytes = frames * numChannels * 4u;
    std::ofstream file(path, std::ios::binary);
    const auto u32 = [&file](std::uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [&file](std::uint16_t v) { file.write(reinterpret_cast<const char*>(&v), 2); };
    file.write("RIFF", 4);
    u32(36u + dataBytes);
    file.write("WAVEfmt ", 8);
    u32(16);
    u16(3); // WAVE_FORMAT_IEEE_FLOAT
    u16(numChannels);
    u32(rate);
    u32(rate * numChannels * 4u);
    u16(static_cast<std::uint16_t>(numChannels * 4u));
    u16(32);
    file.write("data", 4);
    u32(dataBytes);
    for (std::uint32_t i = 0; i < frames; ++i)
        for (const auto& lane : channels)
            file.write(reinterpret_cast<const char*>(&lane[i]), 4);
}
} // namespace

TEST_CASE("demo: ws219 listen to the input for one second", "[.][ws219b1-demo]")
{
    // 08-funcionamiento (b1): AudioHost real con el dispositivo SIMULADO (sin hardware), render determinista de 3 s.
    // «Voz»: entrada 1 = seno de 220 Hz a 0,25 (−12 dBFS de pico), ganancia de entrada +6 dB -> pl1 (TestPlugin a −12
    // dB)
    // -> pl2 (retardo puro de 64: PDC del canal) -> fader 0 dB -> salida 1. «Escuchar entrada» de 1,0 a 2,0 s con
    // AudioHost::setInputListen (lo que hará `channel.listenInput` en b2). Con BACKLINEDSP_WS219_DEMO_DIR escribe el
    // CSV de niveles y el WAV (izquierda: entrada física; derecha: salida 1).
    constexpr int kBlock = 64;
    constexpr int kBlocksPerSecond = 48000 / kBlock;
    constexpr double kHz = 220.0;
    RigOptions options;
    options.inputs = 1;
    options.outputs = 1;
    options.bufferSize = kBlock;
    options.input = [](int, std::int64_t sample)
    {
        return 0.25f *
               static_cast<float>(std::sin(2.0 * std::numbers::pi * 220.0 * static_cast<double>(sample) / 48000.0));
    };
    HostRig rig(options);
    auto voz = channel(1, {1}, {1}, {1, 2});
    voz.name = "Voz";
    voz.inputGainDb = 6.0f;
    rig.session.channels = {voz};
    rig.session.plugins = {pluginModel(1, testPluginRef()), pluginModel(2, fakeRef(kFakeDelay64))};
    rig.session.nextId = {2, 3, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, testGainNormalized(-12.0f)}).ok());
    for (int i = 0; i < 10; ++i) // rampas, suavizado del TestPlugin y mantenimiento
    {
        rig.renderAll(15);
        rig.tick(20);
    }
    REQUIRE(rig.host->inputListenKind(ChannelId{1}) == InputListenKind::Dry);
    const auto generation = rig.generation();

    const std::int64_t start = rig.sim->samplePosition();
    std::vector<float> out;
    out.reserve(static_cast<std::size_t>(3 * 48000));
    for (int b = 0; b < 3 * kBlocksPerSecond; ++b)
    {
        if (b == kBlocksPerSecond)
            rig.host->setInputListen(ChannelId{1}, true); // 1,0 s
        if (b == 2 * kBlocksPerSecond)
            rig.host->setInputListen(ChannelId{1}, false); // 2,0 s
        const auto chunk = rig.render(1);
        out.insert(out.end(), chunk.begin(), chunk.end());
        if (b % 15 == 14)
            rig.tick(20); // el bucle de main (mantenimiento y medidores) cada 20 ms de audio
    }
    REQUIRE(out.size() == static_cast<std::size_t>(3 * 48000));
    std::vector<float> in(out.size());
    for (std::size_t i = 0; i < in.size(); ++i)
        in[i] = options.input(1, start + static_cast<std::int64_t>(i));

    // Escuchando, acabada la rampa: entrada × ganancia de entrada retrasada el PDC (64), bit a bit.
    const float inputGain = graph_detail::stageLinearGain(6.0f);
    const auto ramp = static_cast<std::size_t>(graph_detail::panicRampSamples(48000.0));
    const auto onAt = static_cast<std::size_t>(kBlocksPerSecond * kBlock);
    const auto offAt = static_cast<std::size_t>(2 * kBlocksPerSecond * kBlock);
    std::size_t dryErrors = 0;
    for (std::size_t t = onAt + ramp - 1; t < offAt; ++t)
        dryErrors += out[t] != in[t - 64] * inputGain ? 1u : 0u;

    // Niveles cada 100 ms.
    constexpr std::size_t kWindow = 4800;
    struct Row
    {
        double from = 0.0;
        const char* state = "";
        double rms = 0.0;
        double peak = 0.0;
        double step = 0.0;
    };
    std::vector<Row> rows;
    for (std::size_t w = 0; w < out.size() / kWindow; ++w)
    {
        Row row;
        row.from = static_cast<double>(w) * 0.1;
        row.state = (w >= 10 && w < 20) ? "escucha" : "cadena";
        double sum = 0.0;
        for (std::size_t i = w * kWindow; i < (w + 1) * kWindow; ++i)
        {
            sum += static_cast<double>(out[i]) * static_cast<double>(out[i]);
            row.peak = std::max(row.peak, std::fabs(static_cast<double>(out[i])));
            if (i > 0)
                row.step = std::max(row.step, std::fabs(static_cast<double>(out[i]) - static_cast<double>(out[i - 1])));
        }
        row.rms = std::sqrt(sum / static_cast<double>(kWindow));
        rows.push_back(row);
    }

    const double natural = 0.25 * inputGain * 2.0 * std::sin(std::numbers::pi * kHz / 48000.0); // salto del seno seco
    double processedPeak = 0.0;
    for (std::size_t t = onAt - 4800; t < onAt; ++t)
        processedPeak = std::max(processedPeak, std::fabs(static_cast<double>(out[t])));
    const double jump = 0.25 * inputGain - processedPeak; // |seco − procesado| máx. (en fase: mismo PDC)
    const double bound = natural + jump / static_cast<double>(ramp) + 1e-4;
    double stepOn = 0.0;
    double stepOff = 0.0;
    for (std::size_t t = onAt; t < onAt + ramp + 2; ++t)
        stepOn = std::max(stepOn, std::fabs(static_cast<double>(out[t]) - static_cast<double>(out[t - 1])));
    for (std::size_t t = offAt; t < offAt + ramp + 2; ++t)
        stepOff = std::max(stepOff, std::fabs(static_cast<double>(out[t]) - static_cast<double>(out[t - 1])));

    std::printf(
        "\n=== WS-219 b1: «Escuchar entrada» con AudioHost y el dispositivo SIMULADO (render determinista) ===\n");
    std::printf("Voz: seno de 220 Hz a 0,25 -> entrada +6 dB -> TestPlugin -12 dB -> retardo 64 -> fader 0 dB -> "
                "salida 1.\n");
    std::printf("Escucha de 1,0 a 2,0 s (AudioHost::setInputListen). Bloques de %d muestras a 48 kHz; generación del "
                "grafo %llu.\n\n",
                kBlock, static_cast<unsigned long long>(generation));
    std::printf("%-8s %-8s %10s %10s %10s %12s\n", "t (s)", "estado", "RMS", "RMS dBFS", "pico", "salto máx.");
    for (const Row& row : rows)
        std::printf("%-8.1f %-8s %10.6f %10.2f %10.6f %12.6f\n", row.from, row.state, row.rms, dbfs(row.rms), row.peak,
                    row.step);
    const double before = rows[5].rms;
    const double during = rows[15].rms;
    const double after = rows[25].rms;
    std::printf(
        "\nRMS: antes %.2f dBFS, escuchando %.2f dBFS (%+.2f dB), después %.2f dBFS (%+.3f dB respecto a antes)\n",
        dbfs(before), dbfs(during), dbfs(during) - dbfs(before), dbfs(after), dbfs(after) - dbfs(before));
    std::printf("Escuchando (desde la última muestra de la rampa de %zu): muestras distintas de entrada × %.6f "
                "retrasada 64: %zu de %zu\n",
                ramp, static_cast<double>(inputGain), dryErrors, offAt - onAt - ramp + 1);
    std::printf("Mayor salto entre muestras: al pulsar %.6f, al soltar %.6f; cota señal + salto/rampa %.6f; un cambio "
                "sin rampa saltaría hasta %.6f\n",
                stepOn, stepOff, bound, jump);
    std::printf("Generación del grafo al terminar %llu (pulsar y soltar no recompilan)\n",
                static_cast<unsigned long long>(rig.generation()));

    CHECK(dryErrors == 0);
    CHECK(rig.generation() == generation);
    CHECK(dbfs(during) - dbfs(before) == Approx(12.0).margin(0.1)); // la cadena bajaba 12 dB
    CHECK(dbfs(after) - dbfs(before) == Approx(0.0).margin(0.01));
    CHECK(stepOn <= bound);
    CHECK(stepOff <= bound);

    const std::string dir = envText("BACKLINEDSP_WS219_DEMO_DIR");
    if (!dir.empty())
    {
        const std::filesystem::path folder(dir);
        std::ofstream csv(folder / "08-funcionamiento-niveles.csv");
        csv << "t_desde_s,t_hasta_s,estado,rms,rms_dbfs,pico,salto_max\n";
        for (const Row& row : rows)
        {
            char line[160];
            std::snprintf(line, sizeof(line), "%.1f,%.1f,%s,%.6f,%.2f,%.6f,%.6f\n", row.from, row.from + 0.1, row.state,
                          row.rms, dbfs(row.rms), row.peak, row.step);
            csv << line;
        }
        writeWav(folder / "08-funcionamiento.wav", {in, out});
        std::printf("CSV y WAV escritos en %s\n", dir.c_str());
    }
}
