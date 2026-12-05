// WS-114 (c): lógica pura del modo Canales (rack/ChannelsLogic): filas y textos del patch, selección, nombre, color
// (los guardados se conservan), trim, canales físicos, orden, límites de la edición, qué se bloquea con SHOW y qué
// órdenes genera cada edición, ejecutadas contra el motor simulado. Sin JUCE. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
std::unique_ptr<MockEngine> makeEngine(EditionLimits limits = EditionLimits::unlimited(),
                                       MockScenario scenario = MockScenario::FixtureOnly)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

ChannelId idOf(const RackState& s, std::size_t index)
{
    return s.channels.at(index).id;
}

/// Ningún texto de la lógica sale con doble codificación (UTF-8 leído como Latin-1 deja una «Ã» o un «Â»).
bool looksMojibake(const std::string& text)
{
    return text.find("\xC3\x83") != std::string::npos || text.find("\xC3\x82") != std::string::npos;
}
} // namespace

// ---- Textos del patch y filas ---------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: portsText groups ranges and sorts", "[ws114][ws114c][logic]")
{
    CHECK(portsText({}).empty());
    CHECK(portsText({1}) == "1");
    CHECK(portsText({1, 2}) == "1-2");
    CHECK(portsText({1, 3}) == "1, 3");
    CHECK(portsText({3, 1, 2, 5}) == "1-3, 5");
    CHECK(portsText({2, 2, 1}) == "1-2");
    CHECK(portsText({7, 8, 10, 11, 12}) == "7-8, 10-12");
}

TEST_CASE("ws114c logic: patchSummaryText names the sides and handles a bus and empty patches",
          "[ws114][ws114c][logic]")
{
    ChannelView c;
    c.in = {1};
    c.out = {1, 2};
    CHECK(patchSummaryText(c) == "Ent 1 \xC2\xB7 Sal 1-2");
    c.in.clear();
    CHECK(patchSummaryText(c) == "sin entrada \xC2\xB7 Sal 1-2");
    c.out.clear();
    CHECK(patchSummaryText(c) == "sin entrada \xC2\xB7 sin salida");
    c.bus = true;
    c.out = {5, 6};
    CHECK(patchSummaryText(c) == "Bus \xC2\xB7 Sal 5-6");
    c.out.clear();
    CHECK(patchSummaryText(c) == "Bus \xC2\xB7 sin salida");
}

TEST_CASE("ws114c logic: rows follow the rack order and carry the saved colour", "[ws114][ws114c][logic]")
{
    auto engine = makeEngine();
    const auto rows = channelsRows(engine->state());
    REQUIRE(rows.size() == engine->state().channels.size());
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        INFO(i);
        CHECK(rows[i].number == static_cast<int>(i) + 1);
        CHECK(rows[i].id == engine->state().channels[i].id);
        CHECK(rows[i].name == engine->state().channels[i].name);
        CHECK(rows[i].colourArgb == engine->state().channels[i].colourArgb);
        CHECK(rows[i].colourArgb != 0);
        CHECK_FALSE(looksMojibake(rows[i].accessible));
    }
    CHECK(rows[0].name == "Voz principal");
    CHECK(rows[0].patchText.find("Ent 1") != std::string::npos);
    CHECK(rows[0].accessible.find("Canal 1") == 0);
}

TEST_CASE("ws114c logic: the count text says channels and the Free limit", "[ws114][ws114c][logic]")
{
    auto free = makeEngine(kReferenceLimits);
    CHECK(channelsCountText(free->state()) == "4 de 4 canales (Free)");
    auto pro = makeEngine(EditionLimits::unlimited());
    CHECK(channelsCountText(pro->state()) == "4 canales");
}

TEST_CASE("ws114c logic: the selection survives, falls to the neighbour, and empties", "[ws114][ws114c][logic]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    CHECK(resolveSelection(st, idOf(st, 2), 0) == idOf(st, 2));
    CHECK(resolveSelection(st, ChannelId{}, 1) == idOf(st, 1));
    CHECK(resolveSelection(st, ChannelId{999}, 2) == idOf(st, 2));
    CHECK(resolveSelection(st, ChannelId{999}, 99) == idOf(st, st.channels.size() - 1));
    CHECK(resolveSelection(st, ChannelId{999}, -5) == idOf(st, 0));
    RackState empty;
    CHECK_FALSE(resolveSelection(empty, ChannelId{1}, 0).isValid());
}

// ---- Nombre ---------------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: channel names are trimmed, non-empty, short and without control characters",
          "[ws114][ws114c][logic][name]")
{
    CHECK(normalizeChannelName("  Voz  ") == "Voz");
    CHECK(normalizeChannelName("\t\n x") == "x");
    CHECK(channelNameProblem("Voz").empty());
    CHECK(channelNameProblem("   ").find("Escribe") == 0);
    CHECK(channelNameProblem("").find("Escribe") == 0);
    CHECK(channelNameProblem(std::string(40, 'a')).empty());
    CHECK_FALSE(channelNameProblem(std::string(41, 'a')).empty());
    // 40 caracteres de dos bytes siguen siendo 40 caracteres
    std::string accents;
    for (int i = 0; i < 40; ++i)
        accents += "\xC3\xB1"; // ñ
    CHECK(channelNameLength(accents) == 40);
    CHECK(channelNameProblem(accents).empty());
    CHECK_FALSE(channelNameProblem(accents + "\xC3\xB1").empty());
    CHECK_FALSE(channelNameProblem("a\nb").empty());
    CHECK_FALSE(looksMojibake(channelNameProblem("")));
}

// ---- Color ----------------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: a saved colour outside the palette stays custom and is never remapped",
          "[ws114][ws114c][logic][colour]")
{
    for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
    {
        const auto palette = channelPalette(mode);
        REQUIRE(palette.size() == 12);
        for (std::size_t i = 0; i < palette.size(); ++i)
        {
            const auto c = classifyColour(palette[i], mode);
            CHECK(c.paletteIndex == static_cast<int>(i));
            CHECK_FALSE(c.custom);
            CHECK_FALSE(c.none);
        }
        // El naranja del fixture (#E0A030) no es de ninguna paleta: personalizado, no se reasigna.
        const auto custom = classifyColour(0xFFE0A030, mode);
        CHECK(custom.custom);
        CHECK(custom.paletteIndex == -1);
        // Sin color
        CHECK(classifyColour(0, mode).none);
    }
    // El alfa no cuenta
    const auto dark = channelPalette(ThemeMode::Dark);
    CHECK(classifyColour(dark[3] & 0x00FFFFFFu, ThemeMode::Dark).paletteIndex == 3);
}

TEST_CASE("ws114c logic: colour text parses with or without # and in short form", "[ws114][ws114c][logic][colour]")
{
    CHECK(parseColourText("#E0A030") == 0xFFE0A030u);
    CHECK(parseColourText("e0a030") == 0xFFE0A030u);
    CHECK(parseColourText("  #e0a030 ") == 0xFFE0A030u);
    CHECK(parseColourText("#abc") == 0xFFAABBCCu);
    CHECK_FALSE(parseColourText("").has_value());
    CHECK_FALSE(parseColourText("#").has_value());
    CHECK_FALSE(parseColourText("#12345").has_value());
    CHECK_FALSE(parseColourText("#GGGGGG").has_value());
    CHECK_FALSE(parseColourText("#1234567").has_value());
    CHECK(colourHex(0xFFE0A030) == "#E0A030");
    CHECK(colourHex(0xFF00FF7F) == "#00FF7F");
    CHECK(colourHex(0).empty());
}

// ---- Trim -----------------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: trim text uses the decimal comma and steps snap to half a dB", "[ws114][ws114c][logic][trim]")
{
    CHECK(trimText(0.0f) == "+0,0 dB");
    CHECK(trimText(2.5f) == "+2,5 dB");
    CHECK(trimText(-3.0f) == "\xe2\x88\x92"
                             "3,0 dB");
    CHECK(trimText(-0.04f) == "+0,0 dB");
    CHECK(steppedTrim(0.0f, 1) == 0.5f);
    CHECK(steppedTrim(0.0f, -2) == -1.0f);
    CHECK(steppedTrim(-3.0f, 1) == -2.5f);
    CHECK(steppedTrim(0.3f, 1) == 1.0f); // 0,3 se ajusta a 0,5 y sube un paso
    CHECK(steppedTrim(5.5f, 3) == 6.0f); // tope superior
    CHECK(steppedTrim(-59.5f, -4) == -60.0f);
}

// ---- Canales físicos ------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: port choices come from the device and say who else uses a port",
          "[ws114][ws114c][logic][patch]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto& ch = st.channels[0];
    const auto inputs = portChoices(st, ch, true);
    REQUIRE(inputs.size() == st.io.inputNames.size());
    CHECK(inputs[0].physical == 1);
    CHECK(inputs[0].assigned);
    CHECK_FALSE(inputs[1].assigned);
    CHECK(inputs[0].label.find("Entrada 1") != std::string::npos);
    // Compartir: el canal 2 usa la entrada 2; si el canal 1 también la ve, aparece en sharedWith.
    REQUIRE(engine->setPatchInput(ch.id, 2, true) == CommandResult::Ok);
    const auto shared = portChoices(engine->state(), engine->state().channels[0], true);
    CHECK(shared[1].assigned);
    REQUIRE(shared[1].sharedWith.size() == 1);
    CHECK(shared[1].sharedWith[0] == 2);

    // Un bus no tiene entradas físicas
    ChannelView bus;
    bus.id = ChannelId{77};
    bus.bus = true;
    CHECK(portChoices(st, bus, true).empty());
    CHECK_FALSE(noPortsText(st, true, true).empty());
    CHECK(noPortsText(st, false, false).empty());
    RackState noDevice = st;
    noDevice.io.inputNames.clear();
    noDevice.io.outputNames.clear();
    CHECK(noPortsText(noDevice, true, false).find("Dispositivo") != std::string::npos);
    CHECK(noPortsText(noDevice, false, false).find("salidas") != std::string::npos);
    CHECK_FALSE(looksMojibake(noPortsText(noDevice, true, false)));
}

// ---- Orden ----------------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: the move controls follow the position, SHOW and the engine support",
          "[ws114][ws114c][logic][move]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto first = planMove(st, idOf(st, 0), true);
    CHECK_FALSE(first.canUp);
    CHECK(first.canDown);
    CHECK(first.downIndex == 1);
    CHECK(first.enabled());
    const auto last = planMove(st, idOf(st, st.channels.size() - 1), true);
    CHECK(last.canUp);
    CHECK_FALSE(last.canDown);
    CHECK(last.upIndex == static_cast<int>(st.channels.size()) - 2);
    const auto mid = planMove(st, idOf(st, 1), true);
    CHECK(mid.canUp);
    CHECK(mid.canDown);
    CHECK(mid.upIndex == 0);
    CHECK(mid.downIndex == 2);

    // Sin `channel.move` en el motor: atenuado con el motivo
    const auto unsupported = planMove(st, idOf(st, 1), false);
    CHECK_FALSE(unsupported.enabled());
    CHECK(unsupported.reason == "Mover canales llegará en una versión posterior");
    CHECK(moveUnsupportedText() == unsupported.reason);

    // Con SHOW: bloqueado por SHOW (gana al motivo de WS-135)
    RackState show = st;
    show.showMode = true;
    const auto locked = planMove(show, idOf(show, 1), true);
    CHECK_FALSE(locked.enabled());
    CHECK(locked.reason.find("SHOW") != std::string::npos);
    CHECK_FALSE(planMove(st, ChannelId{999}, true).enabled());
}

// ---- Añadir y quitar ------------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: adding respects the edition limit, SHOW and picks a free name", "[ws114][ws114c][logic][add]")
{
    auto pro = makeEngine(EditionLimits::unlimited());
    const auto plan = planAdd(pro->state(), false);
    CHECK(plan.allowed());
    CHECK(plan.name == "Canal 5");
    CHECK(planAdd(pro->state(), true).name == "Bus 5");

    // El nombre propuesto salta los ya usados
    REQUIRE(pro->renameChannel(idOf(pro->state(), 0), "Canal 5") == CommandResult::Ok);
    CHECK(planAdd(pro->state(), false).name == "Canal 6");

    auto free = makeEngine(kReferenceLimits);
    const auto limited = planAdd(free->state(), false);
    CHECK_FALSE(limited.allowed());
    CHECK(limited.block == AddBlock::LimitReached);
    CHECK(limited.reason.find("4 canales") != std::string::npos);
    CHECK(opsToAdd(free->state(), false).empty());
    CHECK(opsToAdd(free->state(), true).empty()); // los buses cuentan para el mismo límite

    pro->setShowMode(true);
    const auto show = planAdd(pro->state(), false);
    CHECK(show.block == AddBlock::ShowMode);
    CHECK_FALSE(show.allowed());
    CHECK(opsToAdd(pro->state(), true).empty());
}

TEST_CASE("ws114c logic: removal reuses the WS-090 plan and asks for confirmation text",
          "[ws114][ws114c][logic][remove]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    // WS-197: los canales 1 a 4 ya no son fijos
    CHECK(opsToRemove(st, idOf(st, 0)).size() == 1);
    REQUIRE(engine->addChannel("Extra") == CommandResult::Ok);
    const auto extra = engine->state().channels.back().id;
    const auto ops = opsToRemove(engine->state(), extra);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == ChannelOp::Kind::Remove);
    CHECK(ops[0].channel == extra);
    const auto plan = planChannelRemoval(engine->state(), extra);
    CHECK_FALSE(removeConfirmText(plan).empty());
    CHECK_FALSE(looksMojibake(removeConfirmText(plan)));
    CHECK(opsToRemove(engine->state(), ChannelId{999}).empty());
}

// ---- SHOW por contenido ---------------------------------------------------------------------------------------------

TEST_CASE("ws114c logic: SHOW blocks patch, device and structure but not name, colour, trim, mute or solo",
          "[ws114][ws114c][logic][show]")
{
    const auto open = channelsRights(false);
    CHECK(open.name);
    CHECK(open.colour);
    CHECK(open.trim);
    CHECK(open.muteSolo);
    CHECK(open.patch);
    CHECK(open.device);
    CHECK(open.structure);
    const auto show = channelsRights(true);
    CHECK(show.name);
    CHECK(show.colour);
    CHECK(show.trim);
    CHECK(show.muteSolo);
    CHECK_FALSE(show.patch);
    CHECK_FALSE(show.device);
    CHECK_FALSE(show.structure);
    CHECK(channelsShowText(false).empty());
    CHECK(channelsShowText(true).find("SHOW") == 0);
    CHECK_FALSE(looksMojibake(channelsShowText(true)));
    CHECK(channelsTabLabel(ChannelsTab::Channels) == "Canales");
    CHECK(channelsTabLabel(ChannelsTab::Device) == "Dispositivo");
}

// ---- Órdenes que genera cada edición --------------------------------------------------------------------------------

TEST_CASE("ws114c ops: rename trims, validates and skips a no-op", "[ws114][ws114c][ops]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto id = idOf(st, 0);
    const auto ops = opsToRename(st, id, "  Voz solista  ");
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == ChannelOp::Kind::Rename);
    CHECK(ops[0].text == "Voz solista");
    CHECK(opsToRename(st, id, "Voz principal").empty()); // igual que el actual
    CHECK(opsToRename(st, id, "   ").empty());
    CHECK(opsToRename(st, id, std::string(41, 'x')).empty());
    CHECK(opsToRename(st, ChannelId{999}, "x").empty());
}

TEST_CASE("ws114c ops: colour keeps alpha opaque, rejects none and skips the same colour", "[ws114][ws114c][ops]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto id = idOf(st, 0);
    const auto ops = opsToSetColour(st, id, 0x005AA2FF);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].colour == 0xFF5AA2FFu);
    CHECK(opsToSetColour(st, id, 0).empty());
    CHECK(opsToSetColour(st, id, st.channels[0].colourArgb).empty());
    CHECK(opsToSetColour(st, ChannelId{999}, 0xFF5AA2FF).empty());
}

TEST_CASE("ws114c ops: trim, mute, solo and ports toggle from the current state", "[ws114][ws114c][ops]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto id = idOf(st, 2); // Bajo DI, -3 dB
    auto trim = opsToStepTrim(st, id, 1);
    REQUIRE(trim.size() == 1);
    CHECK(trim[0].kind == ChannelOp::Kind::SetTrim);
    CHECK(trim[0].db == -2.5f);
    CHECK(opsToStepTrim(st, id, 0).empty());
    auto reset = opsToResetTrim(st, id);
    REQUIRE(reset.size() == 1);
    CHECK(reset[0].db == 0.0f);
    CHECK(opsToResetTrim(st, idOf(st, 0)).empty()); // ya en 0 dB

    CHECK(opsToToggleMute(st, idOf(st, 3))[0].flag == false); // Bus FX estaba en mute: el toggle lo quita
    CHECK(opsToToggleMute(st, idOf(st, 0))[0].flag == true);
    CHECK(opsToToggleSolo(st, idOf(st, 0))[0].flag == true);
    CHECK(opsToToggleMute(st, ChannelId{999}).empty());

    // Patch: la entrada 1 del canal 1 ya está asignada: el toggle la quita; la 2 la asigna
    const auto off = opsToTogglePort(st, idOf(st, 0), true, 1);
    REQUIRE(off.size() == 1);
    CHECK(off[0].kind == ChannelOp::Kind::PatchIn);
    CHECK(off[0].flag == false);
    CHECK(opsToTogglePort(st, idOf(st, 0), true, 2)[0].flag == true);
    CHECK(opsToTogglePort(st, idOf(st, 0), false, 3)[0].kind == ChannelOp::Kind::PatchOut);
    CHECK(opsToTogglePort(st, idOf(st, 0), true, 0).empty());
}

TEST_CASE("ws114c ops: move goes one step and does nothing at the ends", "[ws114][ws114c][ops][move]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    CHECK(opsToMove(st, idOf(st, 0), -1).empty());
    const auto down = opsToMove(st, idOf(st, 0), +1);
    REQUIRE(down.size() == 1);
    CHECK(down[0].kind == ChannelOp::Kind::Move);
    CHECK(down[0].index == 1);
    const auto up = opsToMove(st, idOf(st, 3), -1);
    REQUIRE(up.size() == 1);
    CHECK(up[0].index == 2);
    CHECK(opsToMove(st, idOf(st, st.channels.size() - 1), +1).empty());
    CHECK(opsToMove(st, ChannelId{999}, +1).empty());
}

TEST_CASE("ws114c ops: add uses the proposed or a valid given name", "[ws114][ws114c][ops][add]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto a = opsToAdd(st, false);
    REQUIRE(a.size() == 1);
    CHECK(a[0].kind == ChannelOp::Kind::Add);
    CHECK(a[0].text == "Canal 5");
    const auto b = opsToAdd(st, true, "  Reverb  ");
    REQUIRE(b.size() == 1);
    CHECK(b[0].kind == ChannelOp::Kind::AddBus);
    CHECK(b[0].text == "Reverb");
    CHECK(opsToAdd(st, false, std::string(80, 'x'))[0].text == "Canal 5"); // nombre inválido: el propuesto
}

// ---- Las órdenes contra el motor simulado ---------------------------------------------------------------------------

TEST_CASE("ws114c apply: every op reaches the source and changes its state", "[ws114][ws114c][apply]")
{
    auto engine = makeEngine();
    const auto id = idOf(engine->state(), 0);

    CHECK(applyChannelOp(*engine, opsToRename(engine->state(), id, "Solista")[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].name == "Solista");

    CHECK(applyChannelOp(*engine, opsToSetColour(engine->state(), id, 0xFF5AA2FF)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].colourArgb == 0xFF5AA2FFu);

    CHECK(applyChannelOp(*engine, opsToStepTrim(engine->state(), id, 4)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].gainDb == 2.0f);

    CHECK(applyChannelOp(*engine, opsToToggleMute(engine->state(), id)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].mute);
    CHECK(applyChannelOp(*engine, opsToToggleSolo(engine->state(), id)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].solo);

    CHECK(applyChannelOp(*engine, opsToTogglePort(engine->state(), id, true, 5)[0]) == CommandResult::Ok);
    CHECK(portsText(engine->state().channels[0].in) == "1, 5");
    CHECK(applyChannelOp(*engine, opsToTogglePort(engine->state(), id, false, 2)[0]) == CommandResult::Ok);
    CHECK(portsText(engine->state().channels[0].out) == "1-2");

    CHECK(applyChannelOp(*engine, opsToMove(engine->state(), id, +1)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[1].id == id);
    CHECK(engine->state().channels[0].name == "Voz 2");

    const auto count = engine->state().channels.size();
    CHECK(applyChannelOp(*engine, opsToAdd(engine->state(), false)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels.size() == count + 1);
    CHECK(engine->state().channels.back().name == "Canal 5");
    CHECK(applyChannelOp(*engine, opsToAdd(engine->state(), true)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels.back().bus);

    const auto extra = engine->state().channels.back().id;
    CHECK(applyChannelOp(*engine, opsToRemove(engine->state(), extra)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels.size() == count + 1);

    for (const auto kind :
         {ChannelOp::Kind::Rename, ChannelOp::Kind::SetColour, ChannelOp::Kind::SetTrim, ChannelOp::Kind::SetMute,
          ChannelOp::Kind::SetSolo, ChannelOp::Kind::PatchIn, ChannelOp::Kind::PatchOut, ChannelOp::Kind::Move,
          ChannelOp::Kind::Add, ChannelOp::Kind::AddBus, ChannelOp::Kind::Remove})
    {
        ChannelOp op;
        op.kind = kind;
        op.db = -1.0f;
        op.flag = true;
        if (kind == ChannelOp::Kind::SetSolo)
            CHECK(channelOpDoneText(op).empty()); // WS-239: el botón Solo ya enseña su estado
        else
            CHECK_FALSE(channelOpDoneText(op).empty());
        CHECK_FALSE(looksMojibake(channelOpDoneText(op)));
    }
}

TEST_CASE("ws114c apply: with SHOW the structure and the patch answer Locked, the rest keeps working",
          "[ws114][ws114c][apply][show]")
{
    auto engine = makeEngine();
    const auto id = idOf(engine->state(), 0);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    const auto& st = engine->state();

    // Bloqueado
    ChannelOp add;
    add.kind = ChannelOp::Kind::Add;
    add.text = "X";
    CHECK(applyChannelOp(*engine, add) == CommandResult::Locked);
    ChannelOp addBus;
    addBus.kind = ChannelOp::Kind::AddBus;
    addBus.text = "X";
    CHECK(applyChannelOp(*engine, addBus) == CommandResult::Locked);
    ChannelOp remove;
    remove.kind = ChannelOp::Kind::Remove;
    remove.channel = idOf(st, 3);
    CHECK(applyChannelOp(*engine, remove) == CommandResult::Locked);
    ChannelOp move;
    move.kind = ChannelOp::Kind::Move;
    move.channel = id;
    move.index = 1;
    CHECK(applyChannelOp(*engine, move) == CommandResult::Locked);
    ChannelOp patch;
    patch.kind = ChannelOp::Kind::PatchIn;
    patch.channel = id;
    patch.port = 2;
    patch.flag = true;
    CHECK(applyChannelOp(*engine, patch) == CommandResult::Locked);
    patch.kind = ChannelOp::Kind::PatchOut;
    CHECK(applyChannelOp(*engine, patch) == CommandResult::Locked);

    // Operativo
    CHECK(applyChannelOp(*engine, opsToRename(engine->state(), id, "En directo")[0]) == CommandResult::Ok);
    CHECK(applyChannelOp(*engine, opsToSetColour(engine->state(), id, 0xFF5AA2FF)[0]) == CommandResult::Ok);
    CHECK(applyChannelOp(*engine, opsToStepTrim(engine->state(), id, 2)[0]) == CommandResult::Ok);
    CHECK(applyChannelOp(*engine, opsToToggleMute(engine->state(), id)[0]) == CommandResult::Ok);
    CHECK(applyChannelOp(*engine, opsToToggleSolo(engine->state(), id)[0]) == CommandResult::Ok);
    CHECK(engine->state().channels[0].name == "En directo");
}

TEST_CASE("ws114c apply: a source without channel.move answers Unsupported and the mock can simulate it",
          "[ws114][ws114c][apply][move]")
{
    auto engine = makeEngine();
    const auto id = idOf(engine->state(), 0);
    CHECK(engine->supportsChannelMove());
    engine->setSupportsChannelMove(false);
    CHECK_FALSE(engine->supportsChannelMove());
    CHECK(engine->moveChannel(id, 1) == CommandResult::Unsupported);
    // moveChannel fuera de rango va al final; si ya está ahí no cambia nada
    engine->setSupportsChannelMove(true);
    CHECK(engine->moveChannel(id, 99) == CommandResult::Ok);
    CHECK(engine->state().channels.back().id == id);
    CHECK(engine->moveChannel(id, 99) == CommandResult::NoChange);
    CHECK(engine->moveChannel(ChannelId{999}, 0) == CommandResult::NotFound);
}

TEST_CASE("ws114c apply: names and colours that the engine would refuse are refused here too", "[ws114][ws114c][apply]")
{
    auto engine = makeEngine();
    const auto id = idOf(engine->state(), 0);
    CHECK(engine->renameChannel(id, "") == CommandResult::Invalid);
    CHECK(engine->renameChannel(ChannelId{999}, "x") == CommandResult::NotFound);
    CHECK(engine->renameChannel(id, "Voz principal") == CommandResult::NoChange);
    CHECK(engine->setChannelColour(id, 0) == CommandResult::Invalid); // el motor exige #RRGGBB
    CHECK(engine->setChannelColour(ChannelId{999}, 0xFF112233) == CommandResult::NotFound);
    CHECK(engine->setChannelColour(id, engine->state().channels[0].colourArgb) == CommandResult::NoChange);
}

TEST_CASE("ws114c ops: setting the trim to a value clamps it and skips the current value", "[ws114][ws114c][ops][trim]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto id = idOf(st, 0);
    const auto up = opsToSetTrim(st, id, 1.5f);
    REQUIRE(up.size() == 1);
    CHECK(up[0].db == 1.5f);
    CHECK(opsToSetTrim(st, id, 99.0f)[0].db == 6.0f);
    CHECK(opsToSetTrim(st, id, 0.0f).empty());
    CHECK(opsToSetTrim(st, ChannelId{999}, 1.0f).empty());
}

// ---- WS-144: menú de patch ------------------------------------------------------------------------------------------

TEST_CASE("ws144 logic: patch options list none, mono and stereo pairs with the labels of WS-140",
          "[ws114][ws114c][logic][patch][ws144]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto& ch = st.channels[0];
    const auto nIn = st.io.inputNames.size();
    const auto options = patchOptions(st, ch, true);
    REQUIRE(options.size() == 1 + nIn + nIn / 2);
    CHECK(options[0].ports.empty());
    CHECK(options[0].label == "Sin entrada");
    CHECK(options[1].label == "Ent 1");
    CHECK(options[1].current); // el canal 1 recibe la entrada 1
    CHECK_FALSE(options[2].current);
    CHECK(options[nIn].label == "Ent " + std::to_string(nIn)); // el último mono
    CHECK(options[nIn + 1].label == "Ent 1-2");
    CHECK(options[nIn + 1].ports == std::vector<int>{1, 2});
    CHECK(options[nIn + 2].label == "Ent 3-4");
    const auto outs = patchOptions(st, ch, false);
    CHECK(outs[1].label == "Sal 1");
    CHECK(outs[1].current);
    CHECK(outs[0].label == "Sin salida");
    // El canal 2 usa la entrada 2: el menú del canal 1 lo dice con su nombre
    CHECK(options[2].usedBy == std::vector<std::string>{st.channels[1].name});
    CHECK(options[2].menuText.find("en uso: " + st.channels[1].name) != std::string::npos);
    CHECK(options[nIn + 1].usedBy.size() == 1); // el par 1-2 incluye la 2
    CHECK(options[1].usedBy.empty());
    CHECK(options[1].menuText.find("en uso") == std::string::npos);
    for (const auto& o : options)
    {
        CHECK_FALSE(looksMojibake(o.menuText));
        CHECK_FALSE(o.label.empty());
    }
    // Un bus no tiene entradas; sí salidas
    ChannelView bus;
    bus.id = ChannelId{77};
    bus.bus = true;
    bus.out = {1, 2};
    CHECK(patchOptions(st, bus, true).empty());
    const auto busOuts = patchOptions(st, bus, false);
    REQUIRE_FALSE(busOuts.empty());
    CHECK(busOuts[st.io.outputNames.size() + 1].current); // Sal 1-2
    // Sin dispositivo no hay nada que ofrecer
    RackState noDevice = st;
    noDevice.io.inputNames.clear();
    CHECK(patchOptions(noDevice, ch, true).empty());
}

TEST_CASE("ws144 logic: a 32 in 32 out device gives 49 options per side", "[ws114][ws114c][logic][patch][ws144]")
{
    auto engine = makeEngine();
    RackState st = engine->state();
    st.io.inputNames.clear();
    st.io.outputNames.clear();
    for (int i = 1; i <= 32; ++i)
    {
        st.io.inputNames.push_back("Mic " + std::to_string(i));
        st.io.outputNames.push_back("Out " + std::to_string(i));
    }
    const auto& ch = st.channels[0];
    const auto in = patchOptions(st, ch, true);
    const auto out = patchOptions(st, ch, false);
    CHECK(in.size() == 49);
    CHECK(out.size() == 49);
    CHECK(in[17].label == "Ent 17");
    CHECK(in[17].menuText == "Ent 17 \xC2\xB7 Mic 17");
    CHECK(in.back().label == "Ent 31-32");
    CHECK(out.back().label == "Sal 31-32");
}

TEST_CASE("ws144 logic: setting a patch replaces it, adds before removing and is empty when nothing changes",
          "[ws114][ws114c][logic][patch][ws144]")
{
    auto engine = makeEngine();
    const auto& st = engine->state();
    const auto id = idOf(st, 0);
    // Ya está en la 1: nada que hacer
    CHECK(opsToSetPatch(st, id, true, {1}).empty());
    // WS-148: de la 1 a la 3 es UNA orden con la lista completa (nunca la unión «1, 3»)
    const auto ops = opsToSetPatch(st, id, true, {3});
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == ChannelOp::Kind::SetPatch);
    CHECK(ops[0].flag); // entrada
    CHECK(ops[0].ports == std::vector<int>{3});
    // Un par desde un mono
    const auto pair = opsToSetPatch(st, id, false, {1, 2});
    REQUIRE(pair.size() == 1);
    CHECK(pair[0].kind == ChannelOp::Kind::SetPatch);
    CHECK_FALSE(pair[0].flag); // salida
    CHECK(pair[0].ports == std::vector<int>{1, 2});
    // Ninguna: lista vacía
    const auto none = opsToSetPatch(st, id, true, {});
    REQUIRE(none.size() == 1);
    CHECK(none[0].ports.empty());
    // `force` devuelve la orden aunque ya esté así (la fuente decide el «sin cambio»)
    CHECK(opsToSetPatch(st, id, true, {1}, true).size() == 1);
    // Se ejecutan contra el motor y el resultado es exactamente lo pedido
    for (const auto& op : ops)
        REQUIRE(applyChannelOp(*engine, op) == CommandResult::Ok);
    CHECK(portsText(engine->state().channels[0].in) == "3");
    for (const auto& op : opsToSetPatch(engine->state(), id, true, {3, 4}))
        REQUIRE(applyChannelOp(*engine, op) == CommandResult::Ok);
    CHECK(portsText(engine->state().channels[0].in) == "3-4");
    // Puertos repetidos o inválidos se ignoran; un canal desconocido no genera órdenes
    CHECK(opsToSetPatch(engine->state(), id, true, {3, 3, 4, 0, -2}).empty());
    CHECK(opsToSetPatch(engine->state(), ChannelId{999}, true, {1}).empty());
    // Un bus no tiene entradas
    ChannelView bus;
    bus.id = ChannelId{77};
    bus.bus = true;
    RackState withBus = engine->state();
    withBus.channels.push_back(bus);
    CHECK(opsToSetPatch(withBus, bus.id, true, {1}).empty());
    // Texto del selector cerrado
    ChannelView c;
    CHECK(patchSelectText(c, true) == "Sin entrada");
    CHECK(patchSelectText(c, false) == "Sin salida");
    c.in = {1, 3};
    c.out = {5, 6};
    CHECK(patchSelectText(c, true) == "Ent 1, 3");
    CHECK(patchSelectText(c, false) == "Sal 5-6");
}

TEST_CASE("ws144 logic: a non consecutive patch is offered as the current option and is not lost",
          "[ws114][ws114c][logic][patch][ws144]")
{
    auto engine = makeEngine();
    const auto id = idOf(engine->state(), 0);
    REQUIRE(engine->setPatchInput(id, 3, true) == CommandResult::Ok); // el canal 1 recibe «1, 3»
    const auto& st = engine->state();
    const auto& ch = st.channels[0];
    CHECK(patchSelectText(ch, true) == "Ent 1, 3");
    const auto options = patchOptions(st, ch, true);
    int ticked = 0;
    for (const auto& o : options)
        if (o.current)
            ++ticked;
    CHECK(ticked == 1);
    REQUIRE(options.size() > 2);
    CHECK(options[1].current); // justo tras «Sin entrada»
    CHECK(options[1].label == "Ent 1, 3");
    CHECK(options[1].ports == std::vector<int>{1, 3});
    CHECK_FALSE(options[0].current);
    // Elegir la opción vigente no cambia nada; elegir otra sustituye el patch entero con una sola orden
    CHECK(opsToSetPatch(st, id, true, options[1].ports).empty());
    const auto ops = opsToSetPatch(st, id, true, {2});
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].ports == std::vector<int>{2});
}
