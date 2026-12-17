// WS-031: pruebas de la lógica de la vista Rack (sin JUCE): proyección del modelo de sesión, comandos contra el motor
// simulado, límites de edición, modo SHOW y mapeo de acciones del menú. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> loadEngine(MockScenario scenario, EditionLimits limits = kReferenceLimits)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

std::vector<std::uint32_t> chainOf(const MockEngine& e, std::size_t channelIndex)
{
    std::vector<std::uint32_t> ids;
    for (const auto& s : e.state().channels[channelIndex].slots)
        ids.push_back(s.id.value);
    return ids;
}

using Ids = std::vector<std::uint32_t>;
} // namespace

TEST_CASE("Rack: el fixture de WS-015 se proyecta en 4 canales con sus cadenas", "[ui][rack]")
{
    const auto engine = loadEngine(MockScenario::FixtureOnly);
    const auto& st = engine->state();
    REQUIRE(st.channels.size() == 4);
    CHECK(st.channels[0].name == "Voz principal");
    CHECK(st.channels[0].colourArgb == 0xFFE0A030u);
    CHECK(chainOf(*engine, 0) == Ids{1, 2});
    CHECK(st.channels[0].slots[0].label == "EQ voz");
    CHECK(st.channels[2].gainDb == -3.0f);
    CHECK(st.channels[3].mute);
    CHECK(snapshotText(st) == "Cue 1: Canci\xC3\xB3n 1 - balada");
    CHECK(rateText(st) == "48 kHz \xC2\xB7 64");
    CHECK(st.usage.channels.used == 4);
    CHECK(st.usage.pluginInstances.used == 2);
    CHECK(freeIndicatorText(st) == "4/4 canales \xC2\xB7 2/5 plugins (Free)");
}

TEST_CASE("Rack: reordenar slots en el mismo canal respeta el hueco de insercion", "[ui][rack][chain]")
{
    auto engine = loadEngine(MockScenario::Demo);
    // Canal 2 (indice 1) tiene Gate, Comp: ids 3 y 4.
    REQUIRE(chainOf(*engine, 1) == Ids{3, 4});

    // Soltar el primero en el hueco 2 (despues del ultimo) lo deja al final.
    CHECK(engine->movePlugin(PluginId{3}, ChannelId{2}, 2) == CommandResult::Ok);
    CHECK(chainOf(*engine, 1) == Ids{4, 3});
    // Soltar en su propia posicion o justo debajo no cambia nada.
    CHECK(engine->movePlugin(PluginId{3}, ChannelId{2}, 1) == CommandResult::NoChange);
    CHECK(engine->movePlugin(PluginId{3}, ChannelId{2}, 2) == CommandResult::NoChange);
    // Subirlo al hueco 0.
    CHECK(engine->movePlugin(PluginId{3}, ChannelId{2}, 0) == CommandResult::Ok);
    CHECK(chainOf(*engine, 1) == Ids{3, 4});
    // Fuera de rango.
    CHECK(engine->movePlugin(PluginId{3}, ChannelId{2}, 9) == CommandResult::Invalid);
    CHECK(engine->movePlugin(PluginId{99}, ChannelId{2}, 0) == CommandResult::NotFound);
}

TEST_CASE("Rack: mover un slot a otro canal lo quita del origen y lo inserta en el hueco", "[ui][rack][chain]")
{
    auto engine = loadEngine(MockScenario::Demo);
    // pl1 (EQ voz) del canal 1 al principio del canal 3.
    const Ids before3 = chainOf(*engine, 2);
    REQUIRE(engine->movePlugin(PluginId{1}, ChannelId{3}, 0) == CommandResult::Ok);
    CHECK(chainOf(*engine, 0) == Ids{2});
    auto expected = Ids{1};
    expected.insert(expected.end(), before3.begin(), before3.end());
    CHECK(chainOf(*engine, 2) == expected);
}

TEST_CASE("Rack: copiar crea un id nuevo con el mismo estado y respeta el limite de plugins", "[ui][rack][limits]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly); // 2 plugins activos de 5
    for (int i = 0; i < 3; ++i)
        REQUIRE(engine->copyPlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::Ok);
    CHECK(engine->state().usage.pluginInstances.used == 5);
    // El motor guarda el original y las copias; la nueva tiene el mismo ref y un id no reutilizado.
    const auto& s = engine->session();
    CHECK(s.plugins.size() == 5);
    CHECK(s.plugins.back().ref.uid == s.plugins.front().ref.uid);
    CHECK(s.plugins.back().id.value == 5);
    CHECK(s.nextId.pl == 6);
    // El sexto ya no cabe en Free; una Pro sin limites si.
    CHECK(engine->copyPlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::LimitReached);
    CHECK(engine->addPlugin(ChannelId{1}, "X") == CommandResult::LimitReached);
    auto pro = loadEngine(MockScenario::FixtureOnly, EditionLimits::unlimited());
    for (int i = 0; i < 10; ++i)
        CHECK(pro->copyPlugin(PluginId{1}, ChannelId{2}, 0) == CommandResult::Ok);
}

TEST_CASE("Rack: Free pone el canal 5 y los plugins sobrantes en gris", "[ui][rack][limits]")
{
    const auto engine = loadEngine(MockScenario::Demo);
    const auto& st = engine->state();
    REQUIRE(st.channels.size() == 5);
    CHECK(st.channels[3].active);
    CHECK_FALSE(st.channels[4].active);
    CHECK_FALSE(st.channels[4].slots.at(0).active); // plugin de un canal inactivo
    CHECK(st.usage.channels.used == 4);
    CHECK(st.usage.channels.max == 4);
    CHECK(st.usage.pluginInstances.used == 5);
    CHECK(st.usage.pluginInstances.max == 5);
    CHECK(freeIndicatorText(st) == "4/4 canales \xC2\xB7 5/5 plugins (Free)");
    // El sexto plugin en orden de cadena (Reverb del canal 4) existe pero no procesa.
    CHECK_FALSE(st.channels[3].slots.at(0).active);
    CHECK(st.channels[0].slots.at(0).active);

    // Sin limites: todo activo y sin indicador Free.
    const auto pro = loadEngine(MockScenario::Demo, EditionLimits::unlimited());
    CHECK(pro->state().channels[4].active);
    CHECK(freeIndicatorText(pro->state()).empty());
}

TEST_CASE("Rack: bypass, mute, solo y bypass de cadena llegan al motor y notifican solo lo afectado",
          "[ui][rack][commands]")
{
    auto engine = loadEngine(MockScenario::Demo);
    std::vector<RackChange> changes;
    engine->setListener([&](const RackChange& c) { changes.push_back(c); });

    CHECK(engine->setBypass(PluginId{1}, true) == CommandResult::Ok);
    CHECK(engine->state().channels[0].slots[0].bypass);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].channels == std::vector<ChannelId>{ChannelId{1}});
    CHECK_FALSE(changes[0].top);
    CHECK(engine->setBypass(PluginId{1}, true) == CommandResult::NoChange);
    CHECK(changes.size() == 1); // sin cambio no hay notificacion

    CHECK(engine->setMute(ChannelId{2}, true) == CommandResult::Ok);
    CHECK(engine->state().channels[1].mute);
    CHECK(changes.back().channels == std::vector<ChannelId>{ChannelId{2}});

    CHECK(engine->setSolo(ChannelId{3}, true) == CommandResult::Ok);
    CHECK(engine->state().channels[2].solo);
    CHECK(engine->soloed().size() == 1);

    CHECK(engine->setChainBypass(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(engine->state().channels[0].slots[1].bypass);
    CHECK(engine->setTrimDb(ChannelId{1}, -6.0f) == CommandResult::Ok);
    CHECK(engine->state().channels[0].gainDb == -6.0f);
    CHECK(engine->setMute(ChannelId{77}, true) == CommandResult::NotFound);
}

TEST_CASE("Rack: el modo SHOW bloquea cargar, descargar y mover plugins pero no los parametros", "[ui][rack][show]")
{
    auto engine = loadEngine(MockScenario::Demo);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->state().showMode);
    CHECK(engine->movePlugin(PluginId{1}, ChannelId{3}, 0) == CommandResult::Locked);
    CHECK(engine->copyPlugin(PluginId{1}, ChannelId{3}, 0) == CommandResult::Locked);
    CHECK(engine->removePlugin(PluginId{1}) == CommandResult::Locked);
    CHECK(engine->addPlugin(ChannelId{1}, "X") == CommandResult::Locked);
    CHECK(chainOf(*engine, 0) == Ids{1, 2});
    CHECK(engine->setBypass(PluginId{1}, true) == CommandResult::Ok);
    CHECK(engine->setMute(ChannelId{1}, true) == CommandResult::Ok);
    CHECK(engine->setTrimDb(ChannelId{1}, -2.0f) == CommandResult::Ok);
    CHECK(engine->setShowMode(false) == CommandResult::Ok);
    CHECK(engine->removePlugin(PluginId{2}) == CommandResult::Ok);
    CHECK(chainOf(*engine, 0) == Ids{1});
}

TEST_CASE("Rack: las acciones del menu de un slot se traducen a comandos del motor", "[ui][rack][menu]")
{
    auto engine = loadEngine(MockScenario::Demo);
    // Bypass alterna.
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::ToggleBypass, {}}) == CommandResult::Ok);
    CHECK(engine->state().channels[0].slots[0].bypass);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::ToggleBypass, {}}) == CommandResult::Ok);
    CHECK_FALSE(engine->state().channels[0].slots[0].bypass);
    // Mover abajo / arriba dentro del canal; en los extremos no hace nada.
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveUp, {}}) == CommandResult::NoChange);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveDown, {}}) == CommandResult::Ok);
    CHECK(chainOf(*engine, 0) == Ids{2, 1});
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveDown, {}}) == CommandResult::NoChange);
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveUp, {}}) == CommandResult::Ok);
    CHECK(chainOf(*engine, 0) == Ids{1, 2});
    // Mover y copiar a otro canal van al final de su cadena.
    CHECK(applySlotChoice(*engine, PluginId{1}, {SlotAction::MoveToChannel, ChannelId{2}}) == CommandResult::Ok);
    CHECK(chainOf(*engine, 1).back() == 1);
    CHECK(applySlotChoice(*engine, PluginId{2}, {SlotAction::CopyToChannel, ChannelId{1}}) ==
          CommandResult::LimitReached);
    CHECK(applySlotChoice(*engine, PluginId{2}, {SlotAction::MoveToChannel, ChannelId{99}}) == CommandResult::NotFound);
    // Reemplazar lo resuelve la vista (abre la biblioteca; NoChange aqui); quitar si.
    CHECK(applySlotChoice(*engine, PluginId{2}, {SlotAction::Replace, {}}) == CommandResult::NoChange);
    CHECK(applySlotChoice(*engine, PluginId{2}, {SlotAction::Remove, {}}) == CommandResult::Ok);
    CHECK(chainOf(*engine, 0).empty());
    CHECK(applySlotChoice(*engine, PluginId{2}, {SlotAction::Remove, {}}) == CommandResult::NotFound);
    CHECK(describeResult(CommandResult::Locked) == "Bloqueado por el modo SHOW");
    CHECK(describeResult(CommandResult::Ok).empty());
}

TEST_CASE("Rack: el hueco de insercion al arrastrar sale de la posicion vertical", "[ui][rack][drag]")
{
    constexpr int pitch = 52; // 44 + 8
    CHECK(gapIndexForY(0, pitch, 3) == 0);
    CHECK(gapIndexForY(25, pitch, 3) == 0);
    CHECK(gapIndexForY(27, pitch, 3) == 1);
    CHECK(gapIndexForY(pitch * 2, pitch, 3) == 2);
    CHECK(gapIndexForY(5000, pitch, 3) == 3);
    CHECK(gapIndexForY(-40, pitch, 3) == 0);
    CHECK(gapIndexForY(100, pitch, 0) == 0);
    CHECK(chainHeight(5, 44, 8) == 6 * 52); // 5 slots + fila "(+)"
    CHECK(chainHeight(0, 56, 12) == 68);
}

TEST_CASE("Rack: los medidores siguen el trim, el mute y el solo del motor simulado", "[ui][rack][meters]")
{
    auto engine = loadEngine(MockScenario::Demo);
    engine->update(1.0);
    engine->update(1.5);
    const auto m1 = engine->meters(ChannelId{1});
    CHECK(m1.in.rmsDb > kMinDb);
    CHECK(m1.out.rmsDb == clampDb(m1.in.rmsDb)); // trim 1 = 0 dB en el fixture
    // Canal inactivo (5.o en Free): sin senal.
    CHECK(engine->meters(ChannelId{5}).in.rmsDb == kMinDb);

    engine->setMute(ChannelId{1}, true);
    engine->update(2.0);
    CHECK(engine->meters(ChannelId{1}).out.rmsDb == kMinDb);
    CHECK(engine->meters(ChannelId{1}).in.rmsDb > kMinDb); // la entrada sigue viva

    engine->setMute(ChannelId{1}, false);
    engine->setSolo(ChannelId{2}, true);
    engine->update(2.5);
    CHECK(engine->meters(ChannelId{1}).out.rmsDb == kMinDb); // otro canal en solo
    CHECK(engine->meters(ChannelId{2}).out.rmsDb > kMinDb);
    CHECK(engine->cpuPercent() > 0.0f);
}

TEST_CASE("Rack: avanzar de snapshot aplica ganancias, mute y bypass guardados", "[ui][rack][snapshots]")
{
    auto engine = loadEngine(MockScenario::Demo);
    REQUIRE(engine->state().snapshots.size() == 3);
    CHECK(engine->state().activeSnapshotIndex == 0);
    CHECK(engine->stepSnapshot(-1) == CommandResult::NoChange); // ya es el primero
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->state().activeSnapshotIndex == 1);
    CHECK(snapshotText(engine->state()) == "Cue 2: Canci\xC3\xB3n 2 - rock");
    CHECK(engine->state().channels[0].gainDb == -1.5f - 0.0f + 0.0f); // 0 dB del fixture - 1,5
    CHECK(engine->stepSnapshot(+1) == CommandResult::Ok);
    CHECK(engine->stepSnapshot(+1) == CommandResult::NoChange); // ya es el ultimo
}

TEST_CASE("Rack: un color de canal invalido en la sesion no inventa un color de interfaz", "[ui][rack]")
{
    const auto engine = loadEngine(MockScenario::FixtureOnly);
    SessionModel session = engine->session();
    session.channels[0].color = "rojo";
    session.channels[1].color = "#12345G";
    const MockEngine other(session);
    CHECK(other.state().channels[0].colourArgb == 0u);
    CHECK(other.state().channels[1].colourArgb == 0u);
    CHECK(other.state().channels[2].colourArgb == 0xFF60C060u);
}

// WS-052: I/O y dispositivo en el motor simulado (WS-034).
TEST_CASE("MockIo: con SHOW activo tasa, buffer, patch, dispositivo y loopback devuelven Locked", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    const auto channel = engine->state().channels[0].id;
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->setSampleRate(96000.0) == CommandResult::Locked);
    CHECK(engine->setBufferSize(128) == CommandResult::Locked);
    CHECK(engine->setPatchInput(channel, 5, true) == CommandResult::Locked);
    CHECK(engine->setPatchOutput(channel, 5, true) == CommandResult::Locked);
    CHECK(engine->startLoopback() == CommandResult::Locked);
    CHECK(engine->selectAudioDevice(AudioDeviceInfo{}) == CommandResult::Locked);
    CHECK(engine->state().sampleRate == 48000.0);
}

TEST_CASE("MockIo: tasa y buffer fuera de la lista ofrecida son Invalid", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    CHECK(engine->setSampleRate(12345.0) == CommandResult::Invalid);
    CHECK(engine->setBufferSize(77) == CommandResult::Invalid);
    CHECK(engine->setSampleRate(96000.0) == CommandResult::Ok);
    CHECK(engine->setBufferSize(128) == CommandResult::Ok);
    CHECK(engine->state().sampleRate == 96000.0);
    CHECK(engine->state().bufferSize == 128);
    CHECK(engine->setBufferSize(128) == CommandResult::NoChange);
}

TEST_CASE("MockIo: el patch asigna y quita sin duplicados y valida canal y rango", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    const auto channel = engine->state().channels[0].id;
    const auto before = engine->state().channels[0].in.size();
    CHECK(engine->setPatchInput(channel, 7, true) == CommandResult::Ok);
    CHECK(engine->state().channels[0].in.size() == before + 1);
    CHECK(engine->setPatchInput(channel, 7, true) == CommandResult::NoChange);
    CHECK(engine->state().channels[0].in.size() == before + 1);
    CHECK(engine->setPatchInput(channel, 7, false) == CommandResult::Ok);
    CHECK(engine->state().channels[0].in.size() == before);
    CHECK(engine->setPatchOutput(channel, 6, true) == CommandResult::Ok);
    CHECK(engine->setPatchOutput(channel, 6, false) == CommandResult::Ok);
    CHECK(engine->setPatchInput(channel, 0, true) == CommandResult::Invalid);
    CHECK(engine->setPatchOutput(channel, 99, true) == CommandResult::Invalid);
    CHECK(engine->setPatchInput(ChannelId{9999}, 1, true) == CommandResult::NotFound);
}

TEST_CASE("MockIo: resetXruns pone el contador a cero y funciona con SHOW activo", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    CHECK(engine->resetXruns() == CommandResult::NoChange);
    engine->injectXruns(12);
    REQUIRE(engine->state().io.xruns == 12);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    CHECK(engine->resetXruns() == CommandResult::Ok);
    CHECK(engine->state().io.xruns == 0);
}

TEST_CASE("MockIo: el loopback pasa de Measuring a Done en la siguiente actualizacion", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    bool ioNotified = false;
    engine->setListener([&](const RackChange& c) { ioNotified = ioNotified || c.io; });
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Idle);
    REQUIRE(engine->startLoopback() == CommandResult::Ok);
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Measuring);
    CHECK(ioNotified);
    engine->update(0.1);
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Done);
    CHECK(engine->state().io.loopback.latencyMs == Catch::Approx(5.3f));
    CHECK(engine->state().io.loopback.latencySamples > 0);
}

TEST_CASE("MockIo: cambiar de dispositivo recorta el patch a los canales existentes", "[ui][rack][io]")
{
    auto engine = loadEngine(MockScenario::FixtureOnly);
    const auto channel = engine->state().channels[0].id;
    REQUIRE(engine->setPatchInput(channel, 8, true) == CommandResult::Ok);
    AudioDeviceInfo device;
    device.backend = "ASIO";
    device.name = "Interfaz de 2 canales";
    device.inputNames = {"In 1", "In 2"};
    device.outputNames = {"Out 1", "Out 2"};
    device.sampleRates = {44100.0};
    device.bufferSizes = {256};
    device.defaultSampleRate = 44100.0;
    device.defaultBufferSize = 256;
    REQUIRE(engine->selectAudioDevice(device) == CommandResult::Ok);
    CHECK(engine->state().io.deviceName == "Interfaz de 2 canales");
    CHECK(engine->state().sampleRate == 44100.0);
    CHECK(engine->state().bufferSize == 256);
    for (const auto& ch : engine->state().channels)
    {
        for (const int p : ch.in)
            CHECK(p <= 2);
        for (const int p : ch.out)
            CHECK(p <= 2);
    }
    CHECK(engine->selectAudioDevice(AudioDeviceInfo{}) == CommandResult::Invalid);
}

TEST_CASE("ws187 la barra de modos de la Free sin tope dice N canales y M plugins sin barra", "[ui][rack][ws187]")
{
    auto engine = loadEngine(MockScenario::Demo, kFreeEditionLimits);
    const auto& st = engine->state();
    CHECK(st.isFreeEdition);
    for (const auto& ch : st.channels)
        CHECK(ch.active); // sin tope no hay canales en gris
    CHECK(freeIndicatorText(st) == std::to_string(st.usage.channels.used) + " canales \xC2\xB7 " +
                                       std::to_string(st.usage.pluginInstances.used) +
                                       (st.usage.pluginInstances.used == 1 ? " plugin" : " plugins"));
    CHECK(freeIndicatorText(st).find('/') == std::string::npos);
    CHECK(freeIndicatorText(st).find("Free") == std::string::npos);
}
