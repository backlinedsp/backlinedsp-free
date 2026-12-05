// WS-076: arrastrar y soltar en el rack. Lógica pura: índice de inserción, decisiones mover / copiar / reemplazar, cupo
// de la edición, SHOW, deshacer y teclado equivalente. Sin JUCE y sin entrada del sistema. Nombres de TEST_CASE sólo
// ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/DragLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SlotView slot(std::uint32_t id, const char* label)
{
    SlotView s;
    s.id = PluginId{id};
    s.label = label;
    s.format = "VST3";
    s.uid = std::string("uid-") + label;
    return s;
}

/// Tres canales: ch1 = [A B C], ch2 = [D], ch3 = [] (el 3 es un grafo cuando `graph`).
RackState makeState(bool graph = false)
{
    RackState st;
    ChannelView c1, c2, c3;
    c1.id = ChannelId{1};
    c2.id = ChannelId{2};
    c3.id = ChannelId{3};
    c1.slots = {slot(1, "A"), slot(2, "B"), slot(3, "C")};
    c2.slots = {slot(4, "D")};
    if (graph)
        c3.shape = ChannelShape::Parallel;
    st.channels = {c1, c2, c3};
    st.usage.pluginInstances = {4, 8};
    return st;
}

std::vector<CardSpan> spans(int count, int h = 56, int gap = 8)
{
    std::vector<CardSpan> out;
    for (int i = 0; i < count; ++i)
        out.push_back({i, i * (h + gap), i * (h + gap) + h});
    return out;
}

DropInput baseInput()
{
    DropInput in;
    in.plugin = PluginId{1};
    in.from = ChannelId{1};
    in.fromIndex = 0;
    in.to = ChannelId{2};
    in.target = {DropKind::Gap, 1};
    in.pluginsUsed = 4;
    in.pluginsMax = 8;
    in.draggedName = "A";
    in.targetName = "D";
    return in;
}
} // namespace

TEST_CASE("ws076 logic: the insertion index follows the vertical position over three cards", "[ws076][logic]")
{
    const auto cards = spans(3); // 0-56, 64-120, 128-184
    // Antes de la primera y su cuarto superior: hueco 0.
    CHECK(dropTargetForY(-5, cards, 3) == DropTarget{DropKind::Gap, 0});
    CHECK(dropTargetForY(10, cards, 3) == DropTarget{DropKind::Gap, 0});
    // Mitad central: reemplazar.
    CHECK(dropTargetForY(28, cards, 3) == DropTarget{DropKind::Card, 0});
    CHECK(dropTargetForY(92, cards, 3) == DropTarget{DropKind::Card, 1});
    // Cuarto inferior y el hueco entre tarjetas: el hueco siguiente.
    CHECK(dropTargetForY(50, cards, 3) == DropTarget{DropKind::Gap, 1});
    CHECK(dropTargetForY(60, cards, 3) == DropTarget{DropKind::Gap, 1});
    CHECK(dropTargetForY(116, cards, 3) == DropTarget{DropKind::Gap, 2});
    // Tras la última: el final.
    CHECK(dropTargetForY(500, cards, 3) == DropTarget{DropKind::Gap, 3});
}

TEST_CASE("ws076 logic: with hidden cards the end of the strip is after all of them", "[ws076][logic]")
{
    // Sólo se ven 2 de 5 (el resto va tras «+3 más»): soltar bajo ellas añade al final de la cadena, no en el hueco 2.
    const auto cards = spans(2);
    CHECK(dropTargetForY(400, cards, 5) == DropTarget{DropKind::Gap, 5});
    CHECK(dropTargetForY(60, cards, 5) == DropTarget{DropKind::Gap, 1});
    CHECK(dropTargetForY(10, {}, 0) == DropTarget{DropKind::Gap, 0});
}

TEST_CASE("ws076 logic: moving inside the same strip ignores the slots own neighbour gaps", "[ws076][logic]")
{
    auto in = baseInput();
    in.to = in.from;
    in.fromIndex = 1;
    in.target = {DropKind::Gap, 1};
    CHECK(decideDrop(in).noop);
    in.target = {DropKind::Gap, 2};
    CHECK(decideDrop(in).noop);
    in.target = {DropKind::Gap, 0};
    auto d = decideDrop(in);
    CHECK(d.valid);
    CHECK(d.action == DropAction::Move);
    CHECK(d.gap == 0);
    CHECK(d.hint == "Mover aquí");
    in.target = {DropKind::Gap, 3};
    CHECK(decideDrop(in).valid);
}

TEST_CASE("ws076 logic: the copy modifier turns a move into a copy and a card into a replacement", "[ws076][logic]")
{
    auto in = baseInput();
    CHECK(decideDrop(in).action == DropAction::Move);
    in.copyModifier = true;
    auto d = decideDrop(in);
    CHECK(d.action == DropAction::Copy);
    CHECK(d.valid);
    CHECK(d.hint == "Copiar aquí");
    // Copiar dentro de la misma tira, junto al propio slot, sí es válido (duplica).
    in.to = in.from;
    in.target = {DropKind::Gap, 1};
    CHECK(decideDrop(in).valid);
    // Encima de una tarjeta siempre es reemplazar, con o sin modificador.
    in.target = {DropKind::Card, 0};
    in.targetPlugin = PluginId{4};
    d = decideDrop(in);
    CHECK(d.action == DropAction::Replace);
    CHECK(d.confirm);
}

TEST_CASE("ws076 logic: replacing asks inline and refuses the same plugin or itself", "[ws076][logic]")
{
    auto in = baseInput();
    in.target = {DropKind::Card, 0};
    in.targetPlugin = PluginId{4};
    auto d = decideDrop(in);
    REQUIRE(d.valid);
    CHECK(d.confirm);
    CHECK(d.confirmText.find("«D»") != std::string::npos);
    CHECK(d.confirmText.find("«A»") != std::string::npos);
    in.sameRef = true;
    d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK_FALSE(d.reason.empty());
    in.sameRef = false;
    in.targetPlugin = in.plugin; // soltar sobre sí mismo
    CHECK(decideDrop(in).noop);
}

TEST_CASE("ws076 logic: the edition limit blocks copies with the reason but not moves or replacements",
          "[ws076][logic]")
{
    auto in = baseInput();
    in.pluginsUsed = 8;
    in.pluginsMax = 8;
    in.copyModifier = true;
    auto d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK(d.action == DropAction::Copy);
    CHECK(d.reason == "Límite de la edición: 8/8 plugins");
    in.copyModifier = false;
    CHECK(decideDrop(in).valid);
    in.target = {DropKind::Card, 0};
    in.targetPlugin = PluginId{4};
    CHECK(decideDrop(in).valid);
    // Sin tope (Pro) copia siempre.
    in.target = {DropKind::Gap, 1};
    in.copyModifier = true;
    in.pluginsMax = EditionLimits::kUnlimited;
    CHECK(decideDrop(in).valid);
    // Canal por encima del límite de canales de la edición.
    in.toActive = false;
    CHECK_FALSE(decideDrop(in).valid);
}

TEST_CASE("ws076 logic: SHOW blocks every drop with its reason", "[ws076][logic]")
{
    auto in = baseInput();
    in.showMode = true;
    for (const auto copy : {false, true})
    {
        in.copyModifier = copy;
        in.target = {DropKind::Gap, 1};
        auto d = decideDrop(in);
        CHECK_FALSE(d.valid);
        CHECK(d.reason.find("SHOW") != std::string::npos);
        in.target = {DropKind::Card, 0};
        in.targetPlugin = PluginId{4};
        d = decideDrop(in);
        CHECK_FALSE(d.valid);
        CHECK_FALSE(d.confirm);
    }
}

TEST_CASE("ws076 logic: strips with free routing are not drop targets", "[ws076][logic]")
{
    auto in = baseInput();
    in.toEditable = false;
    auto d = decideDrop(in);
    CHECK_FALSE(d.valid);
    CHECK(d.reason.find("vista Cadena") != std::string::npos);
    in = baseInput();
    in.fromEditable = false;
    CHECK_FALSE(decideDrop(in).valid);
    in.copyModifier = true; // copiar desde un grafo no toca su origen
    CHECK(decideDrop(in).valid);
}

TEST_CASE("ws076 logic: the gap that restores a plugin lands on its original position", "[ws076][logic]")
{
    auto st = makeState();
    // A (índice 0) se movió al final de ch1: [B C A]. Deshacer = volver al índice 0.
    st.channels[0].slots = {slot(2, "B"), slot(3, "C"), slot(1, "A")};
    CHECK(gapToRestore(st, PluginId{1}, ChannelId{1}, 0) == 0);
    // C (índice 2) se movió al principio: [C A B]. Volver al índice 2 = hueco 3.
    st.channels[0].slots = {slot(3, "C"), slot(1, "A"), slot(2, "B")};
    CHECK(gapToRestore(st, PluginId{3}, ChannelId{1}, 2) == 3);
    // Entre tiras: el índice es el hueco.
    st = makeState();
    CHECK(gapToRestore(st, PluginId{4}, ChannelId{1}, 1) == 1);
    CHECK(gapToRestore(st, PluginId{4}, ChannelId{1}, 99) == 3);
}

TEST_CASE("ws076 logic: undo of a move and of a copy, and why it is refused", "[ws076][logic]")
{
    auto st = makeState();
    RackUndo move;
    move.kind = UndoKind::Move;
    move.plugin = PluginId{4};
    move.channel = ChannelId{2};
    move.index = 0;
    move.label = "D";
    // D vive aún en ch2: «mover de vuelta» a ch2 índice 0.
    auto plan = planUndo(st, move);
    REQUIRE(plan.possible);
    CHECK(plan.plugin == PluginId{4});
    CHECK(plan.channel == ChannelId{2});
    CHECK(undoLabel(move) == "Deshacer: mover «D»");
    // El plugin desapareció: no se puede.
    st.channels[1].slots.clear();
    plan = planUndo(st, move);
    CHECK_FALSE(plan.possible);
    CHECK_FALSE(plan.reason.empty());

    // Copia: el único plugin nuevo de ch1.
    st = makeState();
    RackUndo copy;
    copy.kind = UndoKind::Copy;
    copy.channel = ChannelId{1};
    copy.before = allPluginIds(st);
    copy.label = "A";
    st.channels[0].slots.insert(st.channels[0].slots.begin() + 1, slot(9, "A"));
    plan = planUndo(st, copy);
    REQUIRE(plan.possible);
    CHECK(plan.plugin == PluginId{9});
    CHECK(undoLabel(copy) == "Deshacer: copiar «A»");
    // Si aparece otro plugin además, la copia ya no es identificable.
    st.channels[0].slots.push_back(slot(10, "Z"));
    CHECK_FALSE(planUndo(st, copy).possible);
}

TEST_CASE("ws076 logic: SHOW blocks undo and an empty entry says there is nothing to undo", "[ws076][logic]")
{
    auto st = makeState();
    CHECK_FALSE(planUndo(st, RackUndo{}).possible);
    CHECK(undoLabel(RackUndo{}).empty());
    RackUndo move;
    move.kind = UndoKind::Move;
    move.plugin = PluginId{1};
    move.channel = ChannelId{1};
    st.showMode = true;
    const auto plan = planUndo(st, move);
    CHECK_FALSE(plan.possible);
    CHECK(plan.reason.find("SHOW") != std::string::npos);
}

TEST_CASE("ws076 logic: keyboard moves inside the strip and to the neighbour strips", "[ws076][logic]")
{
    const auto st = makeState();
    // B (índice 1 de 3): arriba = hueco 0, abajo = hueco 3 (después de C).
    auto p = planKeyboardMove(st, PluginId{2}, MoveDir::Up);
    REQUIRE(p.valid);
    CHECK(p.to == ChannelId{1});
    CHECK(p.gap == 0);
    p = planKeyboardMove(st, PluginId{2}, MoveDir::Down);
    REQUIRE(p.valid);
    CHECK(p.gap == 3);
    // Extremos.
    CHECK_FALSE(planKeyboardMove(st, PluginId{1}, MoveDir::Up).valid);
    CHECK_FALSE(planKeyboardMove(st, PluginId{3}, MoveDir::Down).valid);
    // A la tira vecina: misma posición, recortada al final.
    p = planKeyboardMove(st, PluginId{3}, MoveDir::NextStrip);
    REQUIRE(p.valid);
    CHECK(p.to == ChannelId{2});
    CHECK(p.gap == 1);
    p = planKeyboardMove(st, PluginId{4}, MoveDir::PrevStrip);
    REQUIRE(p.valid);
    CHECK(p.to == ChannelId{1});
    CHECK(p.gap == 0);
    CHECK_FALSE(planKeyboardMove(st, PluginId{1}, MoveDir::PrevStrip).valid);
}

TEST_CASE("ws076 logic: keyboard moves respect SHOW and free-routing strips", "[ws076][logic]")
{
    auto st = makeState(true);
    auto p = planKeyboardMove(st, PluginId{4}, MoveDir::NextStrip); // ch3 es un grafo
    CHECK_FALSE(p.valid);
    CHECK(p.reason.find("vista Cadena") != std::string::npos);
    st.showMode = true;
    p = planKeyboardMove(st, PluginId{2}, MoveDir::Up);
    CHECK_FALSE(p.valid);
    CHECK(p.reason.find("SHOW") != std::string::npos);
    CHECK_FALSE(planKeyboardMove(st, PluginId{99}, MoveDir::Up).valid);
}

TEST_CASE("ws076 logic: the planned keyboard move produces the expected order in the session model", "[ws076][logic]")
{
    // El plan (hueco previo a quitar) combina bien con movePluginInSession, que es lo que ejecuta el motor.
    SessionModel session;
    ChannelModel ch;
    ch.id = ChannelId{1};
    for (std::uint32_t i = 1; i <= 3; ++i)
    {
        PluginModel p;
        p.id = PluginId{i};
        session.plugins.push_back(p);
        ch.chain.push_back(p.id);
    }
    session.channels.push_back(ch);
    REQUIRE(movePluginInSession(session, PluginId{1}, ChannelId{1}, 2) == CommandResult::Ok); // «abajo» de A: hueco 2
    CHECK(session.channels[0].chain == std::vector<PluginId>{PluginId{2}, PluginId{1}, PluginId{3}});
    // Deshacer: A está en el índice 1 y vuelve al 0.
    RackState st;
    ChannelView view;
    view.id = ChannelId{1};
    for (const auto id : session.channels[0].chain)
        view.slots.push_back(slot(id.value, "x"));
    st.channels = {view};
    const int gap = gapToRestore(st, PluginId{1}, ChannelId{1}, 0);
    REQUIRE(movePluginInSession(session, PluginId{1}, ChannelId{1}, gap) == CommandResult::Ok);
    CHECK(session.channels[0].chain == std::vector<PluginId>{PluginId{1}, PluginId{2}, PluginId{3}});
}
