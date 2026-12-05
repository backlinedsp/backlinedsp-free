#define _CRT_SECURE_NO_WARNINGS // std::getenv en el test de volcado
// Medida de CA3 de WS-015: guardar 32 canales / 64 plugins con blobs de 100 KB en menos de 200 ms (Release).
// Oculta ([.]) para que ctest no dependa de la velocidad de la máquina: se ejecuta con
//   backlinedsp-tests "[measure]"

#include "backlinedsp/session/SessionIo.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace backlinedsp;

TEST_CASE("guardar 32 canales y 64 plugins con blobs de 100 KB", "[.][measure]")
{
    SessionModel session;
    session.id = "00000000-0000-4000-8000-000000000015";
    session.name = "Medida WS-015";
    session.savedWith = {"BacklineDSP Free", "0.1.0", "windows"};

    for (std::uint32_t c = 1; c <= 32; ++c)
    {
        ChannelModel channel;
        channel.id = ChannelId{c};
        channel.name = "Canal " + std::to_string(c);
        channel.color = "#E0A030";
        channel.in = {static_cast<int>(c)};
        channel.out = {static_cast<int>(c)};
        channel.chain = {PluginId{c * 2 - 1}, PluginId{c * 2}};
        session.channels.push_back(std::move(channel));
    }
    for (std::uint32_t p = 1; p <= 64; ++p)
    {
        PluginModel plugin;
        plugin.id = PluginId{p};
        plugin.label = "Plugin " + std::to_string(p);
        plugin.ref = {PluginFormatId::Vst3, "0F1E2D3C4B5A69788796A5B4C3D2E1F0", "Plugin", "Vendor", "1.0.0",
                      "$VST3/Plugin.vst3"};
        PluginState state;
        state.codec = "juce.vst3";
        state.data.resize(100 * 1024);
        for (std::size_t i = 0; i < state.data.size(); ++i)
            state.data[i] = static_cast<std::byte>((i * 31 + p * 7) & 0xFF); // contenido variado, no comprimible a cero
        plugin.state = std::move(state);
        for (std::uint32_t k = 1; k <= 20; ++k)
            plugin.params.push_back(
                {ParamId{k}, "Param " + std::to_string(k), 0.123f * static_cast<float>(k % 8), "x"});
        session.plugins.push_back(std::move(plugin));
    }
    session.nextId = {33, 65, 1};

    const auto file = std::filesystem::temp_directory_path() / "backlinedsp-ws015-measure.wstage";
    std::vector<double> millis;
    std::size_t bytes = 0;
    for (int run = 0; run < 7; ++run)
    {
        const auto start = std::chrono::steady_clock::now();
        const auto result = saveSessionFile(file, session, true);
        const auto end = std::chrono::steady_clock::now();
        REQUIRE(result.ok);
        millis.push_back(std::chrono::duration<double, std::milli>(end - start).count());
        bytes = std::filesystem::file_size(file);
    }
    const auto serializeStart = std::chrono::steady_clock::now();
    const auto text = serializeSession(session);
    const double serializeMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - serializeStart).count();

    const auto loadStart = std::chrono::steady_clock::now();
    const auto loaded = loadSessionFile(file);
    const double loadMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadStart).count();
    REQUIRE(loaded.session.has_value());
    CHECK(loaded.issues.empty());

    std::sort(millis.begin(), millis.end());
    std::printf("canales=32 plugins=64 blob=100KB archivo=%.2f MB\n", static_cast<double>(bytes) / (1024.0 * 1024.0));
    std::printf("guardado (serializar + escribir atomico + .bak), 7 ejecuciones, ms:");
    for (double m : millis)
        std::printf(" %.1f", m);
    std::printf("\nmediana=%.1f ms  peor=%.1f ms  (umbral CA3 = 200 ms)\n", millis[millis.size() / 2], millis.back());
    std::printf("solo serializar: %.1f ms (%zu bytes)\n", serializeMs, text.size());
    std::printf("carga (leer + parsear + verificar sha256 de 64 blobs): %.1f ms\n", loadMs);

    std::error_code ec;
    std::filesystem::remove(file, ec);
    std::filesystem::remove(file.string() + ".bak", ec);

    CHECK(millis.back() < 200.0);
}

// Escribe el round-trip del fixture en la ruta de BACKLINEDSP_DUMP_FILE para validarlo con jsonschema (03-sanity.log).
TEST_CASE("volcar el round-trip del fixture", "[.][dump]")
{
    const char* target = std::getenv("BACKLINEDSP_DUMP_FILE");
    REQUIRE(target != nullptr);
    const auto parsed =
        loadSessionFile(std::filesystem::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline");
    REQUIRE(parsed.session.has_value());
    std::ofstream out(target, std::ios::binary);
    out << serializeSession(*parsed.session);
}
