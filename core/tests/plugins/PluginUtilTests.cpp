// WS-012: utilidades puras de core/src/plugins (sin plugins ni MessageManager): identificadores VST3/AU, ids de
// parámetro y la tabla de estado compartida entre el audio y main.

#include "../support/ScopedTestThread.h"
#include "plugins/JucePluginInstance.h"
#include "plugins/ParamStateTable.h"
#include "plugins/PluginUid.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::plugins_detail;

TEST_CASE("plugins: VST3 class id parses and formats canonically", "[plugins][uid]")
{
    const auto id = parseVst3ClassId("0f1e2d3c4b5a69788796a5b4c3d2e1f0");
    REQUIRE(id.has_value());
    CHECK((*id)[0] == 0x0F1E2D3Cu);
    CHECK((*id)[3] == 0xC3D2E1F0u);
    CHECK(formatVst3ClassId(*id) == "0F1E2D3C4B5A69788796A5B4C3D2E1F0");
    CHECK_FALSE(parseVst3ClassId("0F1E2D3C4B5A69788796A5B4C3D2E1F").has_value());  // 31
    CHECK_FALSE(parseVst3ClassId("0F1E2D3C4B5A69788796A5B4C3D2E1FG").has_value()); // no hex
    CHECK_FALSE(parseVst3ClassId("ws.test.plugin").has_value());
}

TEST_CASE("plugins: VST3 hashes follow JUCE getHashForRange", "[plugins][uid]")
{
    // uniqueId = hash de getLong1..4: ((l1*31 + l2)*31 + l3)*31 + l4 en uint32.
    CHECK(juceVst3UniqueId(Vst3ClassId{0, 0, 0, 1}) == 1);
    CHECK(juceVst3UniqueId(Vst3ClassId{1, 2, 3, 4}) == 31810);
    // deprecatedUid recorre los 16 bytes del TUID de esta plataforma como `char` con signo.
    const Vst3ClassId id{0x01020304u, 0x05060708u, 0x090A0B0Cu, 0x0D0E0F10u};
    const auto bytes = vst3TuidBytes(id);
#if defined(_WIN32)
    CHECK(bytes[0] == 0x04); // Data1 en little endian (COM_COMPATIBLE)
    CHECK(bytes[4] == 0x06); // Data2
    CHECK(bytes[6] == 0x08); // Data3
#else
    CHECK(bytes[0] == 0x01);
#endif
    CHECK(bytes[8] == 0x09);
    CHECK(bytes[15] == 0x10);
    std::uint32_t expected = 0;
    for (auto b : bytes)
        expected = expected * 31u + static_cast<std::uint32_t>(static_cast<char>(b));
    CHECK(juceVst3DeprecatedUid(id) == static_cast<std::int32_t>(expected));
}

TEST_CASE("plugins: VST3 class id is read from a vstpreset header", "[plugins][uid]")
{
    std::vector<std::byte> preset(48 + 16);
    std::memcpy(preset.data(), "VST3", 4);
    const std::int32_t version = 1;
    std::memcpy(preset.data() + 4, &version, 4);
    std::memcpy(preset.data() + 8, "ABCDEF0123456789ABCDEF0123456789", 32);
    const auto id = vst3ClassIdFromPreset(preset);
    REQUIRE(id.has_value());
    CHECK(formatVst3ClassId(*id) == "ABCDEF0123456789ABCDEF0123456789");

    preset[0] = std::byte{'X'};
    CHECK_FALSE(vst3ClassIdFromPreset(preset).has_value());
    CHECK_FALSE(vst3ClassIdFromPreset(std::span<const std::byte>(preset.data(), 20)).has_value());
}

TEST_CASE("plugins: AU uid converts to and from JUCE identifiers", "[plugins][uid]")
{
    CHECK(auUidFromJuceIdentifier("AudioUnit:Effects/aufx,NoVa,TDRL") == std::optional<std::string>{"aufx:NoVa:TDRL"});
    CHECK(auUidFromJuceIdentifier("AudioUnit:Synths/aumu,Sp 1,Vndr") == std::optional<std::string>{"aumu:Sp 1:Vndr"});
    CHECK_FALSE(auUidFromJuceIdentifier("AudioUnit:Effects/aufx,NoVa").has_value());
    CHECK_FALSE(auUidFromJuceIdentifier("C:/Plugins/Nova.vst3").has_value());
    CHECK(juceIdentifierFromAuUid("aufx:NoVa:TDRL") == std::optional<std::string>{"AudioUnit:aufx,NoVa,TDRL"});
    CHECK_FALSE(juceIdentifierFromAuUid("aufx:NoVa").has_value());
    // Ida y vuelta por el identificador que acepta JUCE.
    CHECK(auUidFromJuceIdentifier(*juceIdentifierFromAuUid("aufx:NoVa:TDRL")) ==
          std::optional<std::string>{"aufx:NoVa:TDRL"});
}

TEST_CASE("plugins: JUCE parameter ids map to stable 32-bit ids", "[plugins][params]")
{
    CHECK(paramIdFromJuceId("1001") == ParamId{1001});
    CHECK(paramIdFromJuceId("0") == ParamId{0});
    CHECK(paramIdFromJuceId("4294967295") == ParamId{0xFFFF'FFFFu}); // ParamID de VST3 sin signo
    const auto hashed = paramIdFromJuceId("drive");
    CHECK(hashed.value <= 0x7FFF'FFFFu);
    CHECK(paramIdFromJuceId("drive") == hashed); // estable
    CHECK(paramIdFromJuceId("drive2") != hashed);
    CHECK(paramIdFromJuceId("12a").value <= 0x7FFF'FFFFu); // no numérico entero: hash
}

TEST_CASE("plugins: ParamStateTable coalesces and keeps the last value under concurrent writers",
          "[plugins][params][stress]")
{
    constexpr std::size_t kParams = 200;
    constexpr int kRounds = 20000;
    ParamStateTable table(kParams);
    std::atomic<bool> done{false};

    // "Audio": escribe valores crecientes en parámetros pares y abre/cierra gestos.
    // WS-065: si un REQUIRE de main lanza, el hilo (acaba solo tras kRounds) se une al salir sin terminar el proceso.
    test::ScopedTestThread audio(
        [&]
        {
            for (int round = 1; round <= kRounds; ++round)
            {
                const auto index = static_cast<std::size_t>((round * 2) % kParams);
                table.publish(index, static_cast<float>(round) / kRounds, ChangeSource::Plugin);
                if (round % 97 == 0)
                    table.setPluginGesture(index, (round / 97) % 2 == 0);
            }
            done = true;
        });

    // "Main": vacía con un buffer pequeño mientras escribe en los impares.
    std::array<ParamUpdate, 16> buffer{};
    std::vector<float> lastSeen(kParams, -1.0f);
    std::size_t received = 0;
    int clientRound = 0;
    while (!done.load() || table.hasPending())
    {
        const auto index = static_cast<std::size_t>((clientRound * 2 + 1) % kParams);
        table.publish(index, 0.5f, ChangeSource::Client);
        ++clientRound;
        const auto count = table.take(buffer);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& update = buffer[i];
            REQUIRE(update.index.value < kParams);
            const bool odd = update.index.value % 2 == 1;
            CHECK(update.source == (odd ? ChangeSource::Client : ChangeSource::Plugin));
            lastSeen[update.index.value] = update.value;
        }
        received += count;
    }
    audio.join();
    while (const auto count = table.take(buffer))
        for (std::size_t i = 0; i < count; ++i)
            lastSeen[buffer[i].index.value] = buffer[i].value;

    // El último valor de cada parámetro par llega siempre a main (no se pierde la última escritura).
    for (std::size_t index = 0; index < kParams; index += 2)
        CHECK(lastSeen[index] == table.value(index));
    CHECK(received > 0);
    CHECK_FALSE(table.hasPending());
    CHECK(table.value(kParams + 5) == 0.0f); // fuera de rango
}

// WS-319: el patrón de «ws063 audio» sin ventanas. Un SKIP/REQUIRE lanza con el hilo de audio ya en marcha: la
// guarda lo para y lo une al desenrollar la pila (con un std::thread unible el proceso terminaba con 0xC0000409).
TEST_CASE("plugins: ScopedTestThread stops and joins the audio thread when the test scope throws",
          "[plugins][ws319][stress]")
{
    auto stop = std::make_shared<std::atomic<bool>>(false);
    auto exited = std::make_shared<std::atomic<bool>>(false);
    auto blocks = std::make_shared<std::atomic<int>>(0);

    auto bodyThatThrowsMidway = [&]
    {
        test::ScopedTestThread audio(
            [stop, exited, blocks]
            {
                while (!stop->load(std::memory_order_acquire))
                {
                    blocks->fetch_add(1);
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                }
                exited->store(true, std::memory_order_release);
            },
            [stop] { stop->store(true, std::memory_order_release); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (blocks->load() < 5 && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        throw std::runtime_error("equivale al SKIP de requireWindowsAllowed()");
    };

    CHECK_THROWS_AS(bodyThatThrowsMidway(), std::runtime_error);
    CHECK(exited->load()); // el hilo ya se unió: no queda nada corriendo ni unible
    CHECK(blocks->load() >= 5);
}
