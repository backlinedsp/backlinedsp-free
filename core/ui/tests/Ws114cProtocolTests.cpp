// WS-114 (c): el modo Canales contra el motor real en proceso (audio simulado). Las órdenes que genera cada edición de
// la ficha (nombre, color, trim, mute, solo, patch, añadir un canal o un bus, quitar) viajan por `channel.set` y
// compañía y el estado vuelve al modelo; con SHOW el motor es la barrera (show.locked para patch y estructura; nombre,
// color, trim, mute y solo siguen). El dispositivo (tasa y búfer) cambia con `audio.setDevice` y la latencia se ve en
// el estado. Sin hardware, sin ventanas y sin entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "OutcomeSupport.h"
#include "Ws060aSupport.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws060a;

namespace
{
const ChannelView* channelOf(const SimRig& rig, ChannelId id)
{
    for (const auto& c : rig.source.state().channels)
        if (c.id == id)
            return &c;
    return nullptr;
}

/// Aplica una orden de la ficha y espera a que el estado del motor cumpla `done`.
template <typename Pred> CommandResult applyAndWait(SimRig& rig, const std::vector<ChannelOp>& ops, Pred done)
{
    REQUIRE(ops.size() == 1);
    const auto result = applyChannelOp(rig.source, ops.front());
    if (result == CommandResult::Ok)
        REQUIRE(rig.waitFor(done));
    return result;
}

/// Un comando enviado por un cliente propio, sin pasar por la fuente ni por la UI, y su resultado.
std::optional<Result> sendRaw(SimRig& rig, const Command& command)
{
    (void)rig.rawState(); // conecta el cliente de pruebas
    const auto id = rig.client.sendCommand(command);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::chrono::steady_clock::now() < deadline)
    {
        rig.pumpOnce();
        while (auto message = rig.client.receive(std::chrono::milliseconds(0)))
            if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == id)
                return *result;
    }
    return std::nullopt;
}
} // namespace

TEST_CASE("ws114c engine: name colour trim mute and solo from the card reach the real engine",
          "[ws114][ws114c][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto id = rig.source.state().channels.at(0).id;

    CHECK(applyAndWait(rig, opsToRename(rig.source.state(), id, "  Solista  "),
                       [&] { return channelOf(rig, id)->name == "Solista"; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToSetColour(rig.source.state(), id, 0xFF5AA2FF),
                       [&] { return channelOf(rig, id)->colourArgb == 0xFF5AA2FFu; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToStepTrim(rig.source.state(), id, 5),
                       [&] { return channelOf(rig, id)->gainDb == 2.5f; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToToggleMute(rig.source.state(), id), [&] { return channelOf(rig, id)->mute; }) ==
          CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToToggleSolo(rig.source.state(), id), [&] { return channelOf(rig, id)->solo; }) ==
          CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToResetTrim(rig.source.state(), id),
                       [&] { return channelOf(rig, id)->gainDb == 0.0f; }) == CommandResult::Ok);

    // Lo que dice el documento de estado del motor es lo mismo que lo que muestra la fuente
    const auto raw = rig.rawState();
    const auto key = toString(id);
    CHECK(raw["channels"][key]["name"].get<std::string>() == "Solista");
    CHECK(raw["channels"][key]["color"].get<std::string>() == "#5AA2FF");
    CHECK(raw["channels"][key]["mute"].get<bool>());
    CHECK(raw["channels"][key]["solo"].get<bool>());
    CHECK(raw["channels"][key]["gainDb"].get<double>() == 0.0);

    // Quitar el mute y el solo
    CHECK(applyAndWait(rig, opsToToggleMute(rig.source.state(), id), [&] { return !channelOf(rig, id)->mute; }) ==
          CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToToggleSolo(rig.source.state(), id), [&] { return !channelOf(rig, id)->solo; }) ==
          CommandResult::Ok);
}

TEST_CASE("ws114c engine: a colour saved in the session is not touched until the user picks another",
          "[ws114][ws114c][protocol]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto id = rig.source.state().channels.at(0).id;
    const auto saved = channelOf(rig, id)->colourArgb;
    REQUIRE(saved == 0xFFE0A030u);
    // Abrir la ficha (clasificar) y no hacer nada: el motor sigue con el mismo color
    CHECK(classifyColour(saved, ThemeMode::Dark).custom);
    CHECK(classifyColour(saved, ThemeMode::Light).custom);
    rig.waitFor([] { return false; }, std::chrono::milliseconds(200));
    CHECK(channelOf(rig, id)->colourArgb == saved);
    CHECK(rig.rawState()["channels"][toString(id)]["color"].get<std::string>() == "#E0A030");
    // Mismo color pedido otra vez: sin cambios, sin tráfico
    CHECK(opsToSetColour(rig.source.state(), id, saved).empty());
    CHECK(rig.source.setChannelColour(id, saved) == CommandResult::NoChange);
    CHECK(rig.source.setChannelColour(id, 0) == CommandResult::Invalid);
}

TEST_CASE("ws114c engine: the patch toggles the physical channels of the device", "[ws114][ws114c][protocol][patch]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 2; }));
    const auto id = rig.source.state().channels.at(0).id;
    const auto choices = portChoices(rig.source.state(), *channelOf(rig, id), true);
    REQUIRE(choices.size() == rig.source.state().io.inputNames.size()); // los canales físicos que dice el motor
    CHECK(choices[0].assigned); // el canal 1 recibe la entrada 1 en la sesión de prueba
    CHECK_FALSE(choices[1].assigned);

    CHECK(applyAndWait(rig, opsToTogglePort(rig.source.state(), id, true, 2),
                       [&] { return portsText(channelOf(rig, id)->in) == "1-2"; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToTogglePort(rig.source.state(), id, true, 1),
                       [&] { return portsText(channelOf(rig, id)->in) == "2"; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToTogglePort(rig.source.state(), id, false, 2),
                       [&] { return portsText(channelOf(rig, id)->out) == "1-2"; }) == CommandResult::Ok);
    // Un canal físico que el dispositivo no tiene se rechaza antes de llegar al motor
    CHECK(rig.source.setPatchInput(id, 9, true) == CommandResult::Invalid);
    // El patch queda reflejado en la lista
    const auto rows = channelsRows(rig.source.state());
    CHECK(rows[0].patchText == "Ent 2 \xC2\xB7 Sal 1-2");
}

TEST_CASE("ws114c engine: adding a channel and a bus and removing them keeps the list in order",
          "[ws114][ws114c][protocol][add]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto before = rig.source.state().channels.size(); // 4 canales y un bus

    const auto addChannel = opsToAdd(rig.source.state(), false);
    REQUIRE(addChannel.size() == 1);
    CHECK(addChannel[0].text == "Canal " + std::to_string(before + 1));
    REQUIRE(applyChannelOp(rig.source, addChannel[0]) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 1; }));
    const auto extra = rig.source.state().channels.back().id;
    CHECK(rig.source.state().channels.back().name == addChannel[0].text);
    CHECK_FALSE(rig.source.state().channels.back().bus);

    const auto addBus = opsToAdd(rig.source.state(), true, "Bus de efectos");
    REQUIRE(addBus.size() == 1);
    REQUIRE(applyChannelOp(rig.source, addBus[0]) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 2; }));
    const auto bus = rig.source.state().channels.back().id;
    CHECK(rig.source.state().channels.back().bus);
    CHECK(rig.source.state().channels.back().name == "Bus de efectos");

    // WS-197: los canales 1 a 4 ya no son fijos (hay operacion de baja); el extra y el bus se quitan
    CHECK(opsToRemove(rig.source.state(), rig.source.state().channels.at(0).id).size() == 1);
    REQUIRE(applyChannelOp(rig.source, opsToRemove(rig.source.state(), bus).front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before + 1; }));
    REQUIRE(applyChannelOp(rig.source, opsToRemove(rig.source.state(), extra).front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.size() == before; }));
    CHECK(channelOf(rig, extra) == nullptr);
    CHECK(channelOf(rig, bus) == nullptr);
}

TEST_CASE("ws114c engine: with SHOW the engine locks patch and structure and keeps name colour trim mute solo",
          "[ws114][ws114c][protocol][show]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    const auto id = rig.source.state().channels.at(0).id;
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    // WS-270: el motor publica showMode antes de contestar `show.set`; se espera la respuesta antes de contar.
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("show.set") != nullptr; }));
    const auto count = rig.source.state().channels.size();
    const auto sentBefore = rig.outcomes.size();

    // La fuente ya no los manda
    CHECK(rig.source.setPatchInput(id, 2, true) == CommandResult::Locked);
    CHECK(rig.source.setPatchOutput(id, 2, true) == CommandResult::Locked);
    CHECK(rig.source.addChannel("X") == CommandResult::Locked);
    CHECK(rig.source.addBus("X", 2) == CommandResult::Locked);
    CHECK(rig.source.removeChannel(rig.source.state().channels.back().id) == CommandResult::Locked);
    CHECK(rig.source.moveChannel(id, 1) != CommandResult::Ok);
    backlinedsp::testing::expectResponseCount(rig, sentBefore, 0);

    // La barrera es el motor: el mismo comando sin pasar por la UI responde show.locked
    ChannelSet patch;
    patch.channelId = id;
    patch.in = std::vector<int>{1, 2};
    const auto lockedPatch = sendRaw(rig, patch);
    REQUIRE(lockedPatch.has_value());
    CHECK_FALSE(lockedPatch->ok);
    REQUIRE(lockedPatch->error.has_value());
    CHECK(lockedPatch->error->code == ErrorCode::ShowLocked);
    const auto lockedAdd = sendRaw(rig, ChannelAdd{"X", {1}, {1}});
    REQUIRE(lockedAdd.has_value());
    CHECK_FALSE(lockedAdd->ok);
    REQUIRE(lockedAdd->error.has_value());
    CHECK(lockedAdd->error->code == ErrorCode::ShowLocked);
    const auto lockedRemove = sendRaw(rig, ChannelRemove{rig.source.state().channels.back().id});
    REQUIRE(lockedRemove.has_value());
    CHECK_FALSE(lockedRemove->ok);
    CHECK(rig.source.state().channels.size() == count);

    // Siguen operativos
    CHECK(applyAndWait(rig, opsToRename(rig.source.state(), id, "En directo"),
                       [&] { return channelOf(rig, id)->name == "En directo"; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToSetColour(rig.source.state(), id, 0xFF4FD18B),
                       [&] { return channelOf(rig, id)->colourArgb == 0xFF4FD18Bu; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToStepTrim(rig.source.state(), id, -2),
                       [&] { return channelOf(rig, id)->gainDb == -1.0f; }) == CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToToggleMute(rig.source.state(), id), [&] { return channelOf(rig, id)->mute; }) ==
          CommandResult::Ok);
    CHECK(applyAndWait(rig, opsToToggleSolo(rig.source.state(), id), [&] { return channelOf(rig, id)->solo; }) ==
          CommandResult::Ok);

    // Y con SHOW el motor tampoco cambia el búfer
    CHECK(rig.source.setBufferSize(128) == CommandResult::Locked);
}

TEST_CASE("ws114c engine: the Dispositivo tab changes the buffer and the new latency shows in the state",
          "[ws114][ws114c][protocol][device]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && !rig.source.state().io.bufferSizes.empty(); }));
    const auto& st = rig.source.state();
    REQUIRE(std::find(st.io.bufferSizes.begin(), st.io.bufferSizes.end(), 64) != st.io.bufferSizes.end());
    CHECK(st.bufferSize == 64);
    const auto larger =
        std::find_if(st.io.bufferSizes.begin(), st.io.bufferSizes.end(), [](int b) { return b >= 256; });
    if (larger == st.io.bufferSizes.end())
    {
        WARN("el dispositivo simulado no ofrece un búfer de 256 o más: se comprueba sólo el de 64");
        return;
    }
    const int target = *larger;
    const auto latencyBefore = st.io.reportedLatencyMs;
    REQUIRE(rig.source.setBufferSize(target) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().bufferSize == target && rig.running(); }));
    CHECK(bufferText(target, rig.source.state().sampleRate).find(std::to_string(target)) == 0);
    CHECK(rig.source.state().io.reportedLatencyMs >=
          latencyBefore); // más búfer, más latencia (o igual si el driver no lo informa)
    CHECK(rig.rawState()["engine"]["audio"]["bufferSize"].get<int>() == target);
    // Volver al búfer anterior
    REQUIRE(rig.source.setBufferSize(64) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().bufferSize == 64 && rig.running(); }));
}

TEST_CASE("ws114c engine: Subir and Bajar send channel.move and the new order comes back",
          "[ws114][ws114c][protocol][move]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    // WS-135 ya esta en el motor: la fuente lo anuncia y los controles de orden salen activos
    REQUIRE(rig.source.supportsChannelMove());
    const auto before = rig.source.state().channels;
    REQUIRE(before.size() >= 3);
    const auto id = before.at(0).id;
    const auto plan = planMove(rig.source.state(), id, rig.source.supportsChannelMove());
    CHECK(plan.enabled());
    CHECK_FALSE(plan.canUp);
    CHECK(plan.canDown);

    // Bajar: el primero pasa al segundo sitio
    const auto down = opsToMove(rig.source.state(), id, +1);
    REQUIRE(down.size() == 1);
    REQUIRE(applyChannelOp(rig.source, down.front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.at(1).id == id; }));
    CHECK(rig.source.state().channels.at(0).id == before.at(1).id);
    CHECK(rig.source.state().channels.size() == before.size());
    const auto order = rig.rawState()["channelOrder"];
    REQUIRE(order.size() == before.size());
    CHECK(order[1].get<std::string>() == toString(id));
    CHECK(order[0].get<std::string>() == toString(before.at(1).id));

    // Subir: vuelve al principio
    REQUIRE(applyChannelOp(rig.source, opsToMove(rig.source.state(), id, -1).front()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().channels.at(0).id == id; }));
    // Los extremos no envian nada
    CHECK(opsToMove(rig.source.state(), id, -1).empty());
    CHECK(rig.source.moveChannel(id, 0) == CommandResult::NoChange);
    CHECK(rig.source.moveChannel(id, 99) == CommandResult::Invalid);
    CHECK(rig.source.moveChannel(ChannelId{999}, 0) == CommandResult::NotFound);

    // Con SHOW: la fuente no lo manda y el motor lo rechaza
    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.moveChannel(id, 1) == CommandResult::Locked);
    const auto locked = sendRaw(rig, ChannelMove{id, 1});
    REQUIRE(locked.has_value());
    CHECK_FALSE(locked->ok);
    REQUIRE(locked->error.has_value());
    CHECK(locked->error->code == ErrorCode::ShowLocked);
    CHECK(rig.source.state().channels.at(0).id == id);
}

// WS-148: la orden única `channel.set {in}` contra el motor real. Se registra CADA lista de entradas que el motor
// publica: pasa de «1» a «2» sin pasar nunca por «1, 2» (la unión que producía el envío en dos pasos).
TEST_CASE("ws148 engine: replacing the input publishes the new list and never the union",
          "[ws114][ws114c][ws148][protocol][patch]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 2; }));
    const auto id = rig.source.state().channels.at(0).id;
    REQUIRE(portsText(channelOf(rig, id)->in) == "1");

    std::vector<std::string> published;
    const auto record = [&]
    {
        const auto text = portsText(channelOf(rig, id)->in);
        if (published.empty() || published.back() != text)
            published.push_back(text);
    };
    rig.source.setListener([&](const RackChange&) { record(); });
    record();

    REQUIRE(rig.source.setChannelPatch(id, true, {2}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return portsText(channelOf(rig, id)->in) == "2"; }));
    rig.waitFor([] { return false; }, std::chrono::milliseconds(300)); // deja pasar cualquier estado posterior
    rig.source.setListener({});

    REQUIRE(published.size() == 2);
    CHECK(published[0] == "1");
    CHECK(published[1] == "2");
    CHECK(std::find(published.begin(), published.end(), "1-2") == published.end());
    CHECK(rig.rawState()["channels"][toString(id)]["in"].dump() == "[2]");
    // La salida con una sola orden también; y quitarlo todo
    REQUIRE(rig.source.setChannelPatch(id, false, {1, 2}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return portsText(channelOf(rig, id)->out) == "1-2"; }));
    REQUIRE(rig.source.setChannelPatch(id, true, {}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->in.empty(); }));
}

TEST_CASE("ws148 engine: setChannelPatch validates before sending and the engine locks it with SHOW",
          "[ws114][ws114c][ws148][protocol][patch][show]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 2; }));
    const auto id = rig.source.state().channels.at(0).id;
    // Asentado: la respuesta de `audio.setDevice` ya llego (tambien pasa por el oyente de resultados)
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; }));
    const auto sent = rig.outcomes.size();
    CHECK(rig.source.setChannelPatch(id, true, {0}) == CommandResult::Invalid);
    CHECK(rig.source.setChannelPatch(id, true, {2, 2}) == CommandResult::Invalid);
    CHECK(rig.source.setChannelPatch(id, true, {9}) == CommandResult::Invalid); // el dispositivo no lo tiene
    CHECK(rig.source.setChannelPatch(ChannelId{999}, true, {1}) == CommandResult::NotFound);
    CHECK(rig.source.setChannelPatch(id, true, {1}) == CommandResult::NoChange);
    backlinedsp::testing::expectResponseCount(rig, sent, 0); // nada de esto llegó al motor
    // Un cliente que se salta la fuente: el motor responde el error del protocolo y no cambia nada
    ChannelSet bad;
    bad.channelId = id;
    bad.in = std::vector<int>{2, 2};
    const auto badResult = sendRaw(rig, bad);
    REQUIRE(badResult.has_value());
    CHECK_FALSE(badResult->ok);
    REQUIRE(badResult->error.has_value());
    CHECK(badResult->error->code == ErrorCode::ProtocolBadMessage);
    CHECK(portsText(channelOf(rig, id)->in) == "1");

    REQUIRE(rig.source.setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.state().showMode; }));
    CHECK(rig.source.setChannelPatch(id, true, {2}) == CommandResult::Locked);
    ChannelSet locked;
    locked.channelId = id;
    locked.in = std::vector<int>{2};
    const auto lockedResult = sendRaw(rig, locked);
    REQUIRE(lockedResult.has_value());
    REQUIRE(lockedResult->error.has_value());
    CHECK(lockedResult->error->code == ErrorCode::ShowLocked);
    CHECK(portsText(channelOf(rig, id)->in) == "1");
}

// WS-148: un rechazo que el motor da DESPUES de aceptar la orden llega al oyente de la fuente (antes se perdia). Se
// provoca de forma determinista: el motor pasa a SHOW por un cliente propio y la fuente, que aun no ha leido ese estado
// (no se llama a `update()`), envia el patch; el motor responde `show.locked`.
TEST_CASE("ws148 engine: a late rejection of the patch reaches the listener and changes nothing",
          "[ws114][ws114c][ws148][protocol][patch]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    REQUIRE(rig.source.selectAudioDevices(simulatedPair()) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 2; }));
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; })); // asentado
    const auto id = rig.source.state().channels.at(0).id;
    std::vector<PatchRejection> rejections;
    rig.source.setPatchRejectedListener([&](const PatchRejection& r) { rejections.push_back(r); });

    (void)rig.rawState(); // conecta el cliente propio
    const auto showId = rig.client.sendCommand(ShowSet{true});
    bool locked = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (!locked && std::chrono::steady_clock::now() < deadline)
    {
        rig.engine->pump(); // sin `source.update()`: la fuente no se entera
        while (auto message = rig.client.receive(std::chrono::milliseconds(5)))
            if (const auto* result = std::get_if<Result>(&*message); result && result->requestId == showId)
                locked = result->ok;
    }
    REQUIRE(locked);
    REQUIRE_FALSE(rig.source.state().showMode); // la fuente sigue creyendo que no hay SHOW

    REQUIRE(rig.source.setChannelPatch(id, true, {2}) == CommandResult::Ok); // sale: no sabe del SHOW
    REQUIRE(rig.waitFor([&] { return !rejections.empty(); }));
    rig.source.setPatchRejectedListener({});
    REQUIRE(rejections.size() == 1);
    CHECK(rejections[0].channel == id);
    CHECK(rejections[0].input);
    CHECK(rejections[0].result == CommandResult::Locked);
    CHECK(portsText(channelOf(rig, id)->in) == "1");
    for (const auto& outcome : rig.outcomes)
        CHECK(outcome.type != "channel.set"); // consumido por el oyente: no sale ademas como aviso general
}

// Una lista de mas de dos entradas ya no llega al motor: la fuente la rechaza antes (y el motor, si se la saltan).
TEST_CASE("ws148 engine: more than two inputs are refused by the source and by the engine",
          "[ws114][ws114c][ws148][protocol][patch]")
{
    SimRig rig;
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    auto wide = simulatedPair();
    wide.inputNames = {"In 1", "In 2", "In 3", "In 4"};
    wide.outputNames = {"Out 1", "Out 2", "Out 3", "Out 4"};
    REQUIRE(rig.source.selectAudioDevices(wide) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 4; }));
    const auto id = rig.source.state().channels.at(0).id;
    CHECK(rig.source.setChannelPatch(id, true, {1, 2, 3}) == CommandResult::Invalid);
    ChannelSet raw;
    raw.channelId = id;
    raw.in = std::vector<int>{1, 2, 3};
    const auto result = sendRaw(rig, raw);
    REQUIRE(result.has_value());
    REQUIRE(result->error.has_value());
    CHECK(result->error->code == ErrorCode::ProtocolBadMessage);
    CHECK(portsText(channelOf(rig, id)->in) == "1");
    // Las salidas no tienen ese limite: cuatro salidas fisicas para un canal si se aceptan
    REQUIRE(rig.source.setChannelPatch(id, false, {1, 2, 3, 4}) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->out == std::vector<int>({1, 2, 3, 4}); }));
}

// WS-148 (B2): una sesion guardada con `[1,1,3]` sigue cargando; alternar un puerto en la matriz de Dispositivo manda
// la lista sin repetidos y en el mismo orden, no con el repetido (que el motor rechaza). Un nodo de entrada admite como
// maximo 2 canales fisicos, asi que los pasos se eligen para que cada lista enviada tenga 1 o 2 puertos.
TEST_CASE("ws148 engine: toggling a port on a session loaded with a repeated list sends it without repeats",
          "[ws114][ws114c][ws148][protocol][patch]")
{
    SimRig rig({},
               [](SessionModel& session)
               {
                   session.channels.at(0).in = {1, 1, 3};
                   session.channels.at(0).out = {2, 2};
               });
    REQUIRE(rig.waitFor([&] { return rig.running(); }));
    auto wide = simulatedPair();
    wide.inputNames = {"In 1", "In 2", "In 3", "In 4", "In 5"};
    REQUIRE(rig.source.selectAudioDevices(wide) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.running() && rig.source.state().io.inputNames.size() >= 5; }));
    const auto id = rig.source.state().channels.at(0).id;
    REQUIRE(channelOf(rig, id)->in == std::vector<int>({1, 1, 3}));                    // cargo tal cual
    REQUIRE(rig.waitFor([&] { return rig.outcomeOf("audio.setDevice") != nullptr; })); // asentado
    const auto before = rig.outcomes.size();
    // Quitar el 3 de `[1,1,3]`: sin deduplicar se enviaria `[1,1]` y el motor lo rechazaria; ahora `[1]`
    REQUIRE(rig.source.setPatchInput(id, 3, false) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->in == std::vector<int>({1}); }));
    REQUIRE(rig.source.setPatchInput(id, 5, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->in == std::vector<int>({1, 5}); }));
    // La salida `[2,2]`: asignar el 1 manda `[2,1]` (el orden se conserva), no `[2,2,1]`
    REQUIRE(rig.source.setPatchOutput(id, 1, true) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return channelOf(rig, id)->out == std::vector<int>({2, 1}); }));
    int patches = 0;
    for (std::size_t i = before; i < rig.outcomes.size(); ++i)
        if (rig.outcomes[i].type == "channel.set")
        {
            ++patches;
            CHECK(rig.outcomes[i].result == CommandResult::Ok); // ningun rechazo del motor
        }
    CHECK(patches == 3);
}
