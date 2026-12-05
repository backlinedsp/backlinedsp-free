// WS-081: diferencias entre el estado vivo y un snapshot (qué cambiará / cambios desde el recall) y marcas de la vista
// previa. Lógica pura sobre RackState. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
/// Dos canales ("Voz", "Guitarra"), el primero con dos plugins, el segundo con un envío; todo a 0 dB y sin mute.
RackState baseState()
{
    RackState s;
    for (std::uint32_t c = 1; c <= 2; ++c)
    {
        ChannelView ch;
        ch.id = ChannelId{c};
        ch.name = c == 1 ? "Voz" : "Guitarra";
        s.channels.push_back(ch);
        s.live.channels.push_back({ch.id, 0.0f, false});
    }
    for (std::uint32_t p = 1; p <= 2; ++p)
    {
        SlotView slot;
        slot.id = PluginId{p};
        slot.label = p == 1 ? "EQ voz" : "Comp voz";
        s.channels[0].slots.push_back(slot);
        ValuePlugin vp;
        vp.id = slot.id;
        vp.params = {{ParamId{1}, 0.50f, 0, "Gain"}, {ParamId{2}, 0.25f, 4, "Modo"}};
        s.live.plugins.push_back(vp);
    }
    s.channels[1].sends.push_back({makeNodeId(NodeSpace::Host, 7), "-> Bus FX", false});
    s.live.sends.push_back({makeNodeId(NodeSpace::Host, 7), -12.0f, false});
    return s;
}

/// Un snapshot que guarda exactamente el estado vivo (la diferencia es vacía).
SnapshotValues sameAs(const RackState& s)
{
    return s.live;
}
} // namespace

TEST_CASE("ws081 diff: un snapshot igual al estado vivo no tiene cambios", "[ws081][diff]")
{
    const auto s = baseState();
    const auto diff = diffSnapshot(s, sameAs(s));
    CHECK(diff.empty());
    CHECK(diff.total == 0);
    CHECK(diff.channels.empty());
    CHECK(recallButtonText(diff.total) == "Recall");
}

TEST_CASE("ws081 diff: mute y trim por canal con el delta en dB", "[ws081][diff]")
{
    auto s = baseState();
    auto target = sameAs(s);
    target.channels[0].mute = true;
    target.channels[0].gainDb = 2.0f;
    target.channels[1].gainDb = -3.5f;
    const auto diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 2);
    CHECK(diff.total == 3);
    CHECK(diff.mutes == 1);
    CHECK(diff.trims == 2);
    const auto chips = chipTexts(diff.channels[0]);
    REQUIRE(chips.size() == 2);
    CHECK(chips[0] == "mute");
    CHECK(chips[1] == "fader +2,0 dB");
    CHECK(chipTexts(diff.channels[1]) == std::vector<std::string>{"fader −3,5 dB"});
    CHECK(diff.channels[0].position == 1);
    CHECK(diff.channels[0].name == "Voz");

    // Quitar el mute del que ya lo tiene se dice distinto.
    s.live.channels[0].mute = true;
    target.channels[0].mute = false;
    CHECK(chipTexts(diffSnapshot(s, target).channels[0])[0] == "sin mute");
}

TEST_CASE("ws081 diff: el trim por debajo de la tolerancia no cuenta", "[ws081][diff][tolerance]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    target.channels[0].gainDb = kDiffGainToleranceDb * 0.9f;
    CHECK(diffSnapshot(s, target).empty());
    target.channels[0].gainDb = kDiffGainToleranceDb * 1.1f;
    CHECK(diffSnapshot(s, target).trims == 1);
}

TEST_CASE("ws081 diff: tolerancia de parametros continuos (0,5 %) y discretos (medio paso)", "[ws081][diff][tolerance]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    // Continuo (Gain, steps = 0): 0,4 % es ruido; 1 % es cambio.
    target.plugins[0].params[0].value = 0.504f;
    CHECK(diffSnapshot(s, target).empty());
    target.plugins[0].params[0].value = 0.51f;
    CHECK(diffSnapshot(s, target).params == 1);

    // Discreto (Modo, 4 pasos de 0,25): menos de medio paso (0,125) es el mismo paso; un paso entero es cambio.
    target = sameAs(s);
    target.plugins[0].params[1].value = 0.25f + 0.10f;
    CHECK(diffSnapshot(s, target).empty());
    target.plugins[0].params[1].value = 0.50f;
    CHECK(diffSnapshot(s, target).params == 1);
    CHECK(paramTolerance(0) == kDiffParamToleranceFraction);
    CHECK(paramTolerance(5) == 0.125f);
}

TEST_CASE("ws081 diff: bypass y parametros se agrupan por plugin con valor actual y del snapshot", "[ws081][diff]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    target.plugins[0].bypass = true;
    target.plugins[1].params[0].value = 0.80f;
    target.plugins[1].params[1].value = 1.00f;
    const auto diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 1);
    CHECK(diff.bypasses == 1);
    CHECK(diff.params == 2);
    CHECK(diff.total == 3);
    const auto& items = diff.channels[0].items;
    REQUIRE(items.size() == 2);
    CHECK(items[0].kind == DiffKind::Bypass);
    CHECK(items[0].chip == "bypass EQ voz");
    CHECK(items[1].kind == DiffKind::Params);
    CHECK(items[1].chip == "2 parámetros");
    REQUIRE(items[1].details.size() == 2);
    CHECK(items[1].details[0].find("Gain") != std::string::npos);
    CHECK(items[1].details[0].find("50 %") != std::string::npos);
    CHECK(items[1].details[0].find("80 %") != std::string::npos);
    CHECK(items[1].details[0].find("+30 pt") != std::string::npos);

    // Y a la inversa: un plugin en bypass que el snapshot activa.
    auto live = baseState();
    live.live.plugins[0].bypass = true;
    CHECK(diffSnapshot(live, sameAs(baseState())).channels[0].items[0].chip == "activa EQ voz");
}

TEST_CASE("ws081 diff: los envios cambian por nivel o por mute y se resumen en una chip", "[ws081][diff]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    target.sends[0].gainDb = -6.0f;
    auto diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 1);
    CHECK(diff.sends == 1);
    CHECK(chipTexts(diff.channels[0]) == std::vector<std::string>{"1 envío"});
    CHECK(diff.channels[0].items[0].details[0].find("−12,0 dB") != std::string::npos);
    CHECK(diff.channels[0].items[0].details[0].find("−6,0 dB") != std::string::npos);

    target = sameAs(s);
    target.sends[0].mute = true;
    CHECK(diffSnapshot(s, target).sends == 1);
}

TEST_CASE("ws081 diff: lo que el snapshot referencia y ya no existe va aparte", "[ws081][diff][missing]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    target.plugins.push_back({PluginId{99}, true, {}});
    target.channels.push_back({ChannelId{42}, 0.0f, false});
    const auto diff = diffSnapshot(s, target);
    CHECK(diff.channels.empty());
    REQUIRE(diff.missing.size() == 2);
    CHECK(diff.absent == 2);
    CHECK(diff.total == 2);
    CHECK(diff.missing[0].kind == DiffKind::Missing);
    CHECK(diff.missing[0].chip.find("canal") != std::string::npos);
    CHECK(diff.missing[1].chip.find("plugin") != std::string::npos);
}

TEST_CASE("ws081 diff: solo se compara lo que el snapshot guarda y el orden es el de la sesion", "[ws081][diff][order]")
{
    const auto s = baseState();
    // El snapshot no guarda el plugin 2 ni el canal 2: aunque el vivo sea distinto, no hay nada que comparar.
    SnapshotValues target;
    target.channels.push_back({ChannelId{1}, 0.0f, false});
    target.plugins.push_back({PluginId{1}, false, {}});
    CHECK(diffSnapshot(s, target).empty());

    // Cambios en el orden inverso de la sesión: la salida sigue el orden de la sesión y es estable.
    auto all = sameAs(s);
    all.channels[1].mute = true;
    all.channels[0].mute = true;
    std::reverse(all.channels.begin(), all.channels.end());
    const auto a = diffSnapshot(s, all);
    const auto b = diffSnapshot(s, all);
    REQUIRE(a.channels.size() == 2);
    CHECK(a.channels[0].channel == ChannelId{1});
    CHECK(a.channels[1].channel == ChannelId{2});
    CHECK(a == b);
}

TEST_CASE("ws081 diff: textos del boton Recall y del siguiente", "[ws081][diff]")
{
    CHECK(recallButtonText(0) == "Recall");
    CHECK(recallButtonText(1) == "Recall (1 cambio)");
    CHECK(recallButtonText(12) == "Recall (12 cambios)");
    CHECK(changesText(1) == "1 cambio");
    CHECK(changesText(5) == "5 cambios");

    auto s = baseState();
    s.snapshots.resize(3);
    s.activeSnapshotIndex = 1;
    CHECK(neighbourSnapshotIndex(s, +1) == 2);
    CHECK(neighbourSnapshotIndex(s, -1) == 0);
    s.activeSnapshotIndex = 2;
    CHECK(neighbourSnapshotIndex(s, +1) == -1);
    s.activeSnapshotIndex = -1;
    CHECK(neighbourSnapshotIndex(s, +1) == -1);
}

TEST_CASE("ws081 diff: marcas de la vista previa por canal, plugin, trim, mute y envio", "[ws081][diff][preview]")
{
    const auto s = baseState();
    auto target = sameAs(s);
    target.channels[0].mute = true;
    target.channels[1].gainDb = 1.0f;
    target.plugins[1].bypass = true;
    target.sends[0].gainDb = 0.0f;
    const auto marks = previewMarks(diffSnapshot(s, target));
    CHECK(marks.any);
    CHECK(marks.mute == std::vector<ChannelId>{ChannelId{1}});
    CHECK(marks.trim == std::vector<ChannelId>{ChannelId{2}});
    CHECK(marks.slots == std::vector<PluginId>{PluginId{2}});
    CHECK(marks.sends == std::vector<ChannelId>{ChannelId{2}});
    CHECK(marks.header.size() == 2);

    CHECK_FALSE(previewMarks(diffSnapshot(s, sameAs(s))).any);
}

TEST_CASE("ws081 diff: el motor simulado publica lo guardado y lo vivo", "[ws081][diff][mock]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    const auto& st = engine->state();
    REQUIRE(st.snapshots.size() == 3);
    CHECK(st.live.channels.size() == st.channels.size());
    CHECK_FALSE(st.snapshots[2].values.channels.empty());

    // Tras un recall el estado vivo coincide con el snapshot activo: sin cambios.
    REQUIRE(engine->recallSnapshot(st.snapshots[2].id) == CommandResult::Ok);
    CHECK(diffAgainstSnapshot(st, 2).empty());
    // El anterior sí difiere (el snapshot 3 sube 1 dB todos los canales).
    CHECK_FALSE(diffAgainstSnapshot(st, 1).empty());
    CHECK(diffAgainstSnapshot(st, 1).trims > 0);

    // Un cambio en directo aparece como "cambios desde el recall" del activo.
    REQUIRE(engine->setMute(st.channels[0].id, !st.channels[0].mute) == CommandResult::Ok);
    const auto since = diffAgainstSnapshot(st, st.activeSnapshotIndex);
    CHECK(since.mutes == 1);
    CHECK(since.total == 1);

    // Actualizar el snapshot con esos cambios los absorbe.
    REQUIRE(engine->updateSnapshot(st.snapshots[static_cast<std::size_t>(st.activeSnapshotIndex)].id) ==
            CommandResult::Ok);
    CHECK(diffAgainstSnapshot(st, st.activeSnapshotIndex).empty());

    CHECK(diffAgainstSnapshot(st, -1).empty());
    CHECK(diffAgainstSnapshot(st, 99).empty());
}
