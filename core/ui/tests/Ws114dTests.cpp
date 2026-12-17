// WS-114 (d): lógica pura del modo Mapping (rack/MappingLogic): filas a partir de los bindings, los Program Change y
// las teclas de los snapshots; filtro; cabecera; seguimiento del aprendizaje y del último valor; SHOW; validación; qué
// órdenes genera cada edición (ejecutadas contra el MockEngine); reparto de columnas y borrador de «Añadir asignación».
// Sin ventanas ni dispositivos MIDI. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SnapshotView snap(std::uint32_t id, const char* name, std::optional<MidiProgramChange> trigger = std::nullopt,
                  const char* key = "")
{
    SnapshotView s;
    s.id = SnapshotId{id};
    s.name = name;
    s.trigger = trigger;
    s.keyTrigger = key;
    return s;
}

Binding binding(std::uint32_t id, MidiSourceKind kind, int channel, int number, ControlAction action)
{
    Binding b;
    b.id = id;
    b.source = MidiSource{kind, channel, number, std::nullopt};
    b.action = action;
    return b;
}

ControlAction recall(std::uint32_t snapshot)
{
    ControlAction a;
    a.kind = ControlActionKind::RecallSnapshot;
    a.snapshot = SnapshotId{snapshot};
    return a;
}

ControlAction param(std::uint32_t plugin, std::uint32_t paramId, float min = 0.0f, float max = 1.0f, bool inv = false)
{
    ControlAction a;
    a.kind = ControlActionKind::SetParam;
    a.param = {PluginId{plugin}, ParamId{paramId}};
    a.min = min;
    a.max = max;
    a.inverted = inv;
    return a;
}

ControlAction bypass(std::uint32_t plugin)
{
    ControlAction a;
    a.kind = ControlActionKind::SetBypass;
    a.plugin = PluginId{plugin};
    return a;
}

ControlAction mute(std::uint32_t channel)
{
    ControlAction a;
    a.kind = ControlActionKind::SetMute;
    a.channel = ChannelId{channel};
    return a;
}

ControlAction panicAction()
{
    ControlAction a;
    a.kind = ControlActionKind::Panic;
    return a;
}

ControlAction step(int delta)
{
    ControlAction a;
    a.kind = ControlActionKind::StepSnapshot;
    a.step = delta;
    return a;
}

RackState baseState()
{
    RackState st;
    ChannelView voz;
    voz.id = ChannelId{1};
    voz.name = "Voz";
    SlotView eq;
    eq.id = PluginId{1};
    eq.label = "EQ";
    voz.slots = {eq};
    ChannelView bajo;
    bajo.id = ChannelId{2};
    bajo.name = "Bajo";
    SlotView comp;
    comp.id = PluginId{2};
    comp.label = "Comp";
    bajo.slots = {comp};
    st.channels = {voz, bajo};
    st.snapshots = {snap(1, "Intro", MidiProgramChange{1, 4}), snap(2, "Estrofa"),
                    snap(3, "Final", std::nullopt, "ctrl+3")};
    st.control.known = true;
    return st;
}

const MappingRow* find(const std::vector<MappingRow>& rows, const std::string& id)
{
    for (const auto& r : rows)
        if (r.id == id)
            return &r;
    return nullptr;
}

std::vector<std::string> ids(const std::vector<MappingRow>& rows)
{
    std::vector<std::string> out;
    for (const auto& r : rows)
        out.push_back(r.id);
    return out;
}

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}
} // namespace

// ---- Filas ----------------------------------------------------------------------------------------------------------

TEST_CASE("ws114d rows: panic first, then PC and key of every snapshot in session order", "[ws114][ws114d][rows]")
{
    const auto rows = buildMappingRows(baseState());
    CHECK(ids(rows) ==
          std::vector<std::string>{"panic", "sn1:pc", "sn1:key", "sn2:pc", "sn2:key", "sn3:pc", "sn3:key"});

    const auto* panic = find(rows, "panic");
    REQUIRE(panic != nullptr);
    CHECK(panic->kind == MappingRow::Kind::Panic);
    CHECK_FALSE(panic->assigned);
    CHECK(panic->actionText == "Pánico");

    const auto* pc1 = find(rows, "sn1:pc"); // el disparador de la sesión
    REQUIRE(pc1 != nullptr);
    CHECK(pc1->kind == MappingRow::Kind::SnapshotMidi);
    CHECK(pc1->assigned);
    CHECK(pc1->source == MapSource::ProgramChange);
    CHECK(pc1->sourceText == "Program Change");
    CHECK(pc1->detail == "PC 4 · canal 1");
    CHECK(pc1->actionText == "Recuperar cue");
    CHECK(pc1->target == "1 · Intro");

    const auto* pc2 = find(rows, "sn2:pc"); // sin nada: hueco
    REQUIRE(pc2 != nullptr);
    CHECK_FALSE(pc2->assigned);
    CHECK(pc2->detail == "Sin asignar");
    CHECK(pc2->snapshot == SnapshotId{2});

    const auto* key3 = find(rows, "sn3:key");
    REQUIRE(key3 != nullptr);
    CHECK(key3->kind == MappingRow::Kind::SnapshotKey);
    CHECK(key3->assigned);
    CHECK(key3->source == MapSource::Key);
    CHECK(key3->detail == "Ctrl+3");
    CHECK(key3->target == "3 · Final");
    CHECK_FALSE(find(rows, "sn1:key")->assigned);
}

TEST_CASE("ws114d rows: a recall binding replaces the placeholder, keeps the trigger row and a dead target is flagged",
          "[ws114][ws114d][rows]")
{
    auto st = baseState();
    st.control.bindings = {binding(5, MidiSourceKind::ProgramChange, 1, 12, recall(2)),
                           binding(6, MidiSourceKind::ControlChange, 0, 20, recall(1)),
                           binding(7, MidiSourceKind::Note, 10, 36, recall(9))}; // snapshot que ya no existe
    const auto rows = buildMappingRows(st);
    CHECK(ids(rows) ==
          std::vector<std::string>{"panic", "bd6", "sn1:pc", "sn1:key", "bd5", "sn2:key", "sn3:pc", "sn3:key", "bd7"});

    const auto* b5 = find(rows, "bd5");
    REQUIRE(b5 != nullptr);
    CHECK(b5->kind == MappingRow::Kind::Binding);
    CHECK(b5->bindingId == 5);
    CHECK(b5->detail == "PC 12 · canal 1");
    CHECK(b5->target == "2 · Estrofa");
    CHECK_FALSE(b5->broken);
    CHECK(find(rows, "sn2:pc") == nullptr); // ya no hay hueco para ese snapshot
    CHECK(find(rows, "bd6")->source == MapSource::ControlChange);
    CHECK(find(rows, "bd6")->detail == "CC 20 · cualquier canal");

    const auto* dead = find(rows, "bd7");
    REQUIRE(dead != nullptr);
    CHECK(dead->broken);
    CHECK(dead->target == "Cue borrado");
}

TEST_CASE("ws114d rows: CC to parameter, bypass, mute, step and panic bindings say what they do",
          "[ws114][ws114d][rows]")
{
    auto st = baseState();
    st.control.bindings = {binding(1, MidiSourceKind::ControlChange, 1, 7, param(1, 1001, 0.2f, 0.8f, true)),
                           binding(2, MidiSourceKind::ControlChange, 1, 8, bypass(2)),
                           binding(3, MidiSourceKind::Note, 10, 40, mute(2)),
                           binding(4, MidiSourceKind::Note, 10, 41, step(-1)),
                           binding(5, MidiSourceKind::Note, 10, 36, panicAction()),
                           binding(6, MidiSourceKind::ControlChange, 1, 9, param(7, 5))}; // plugin borrado
    MappingBuildOptions options;
    options.paramName = [](const ParamAddress& a)
    { return a.param.value == 1001 ? std::string("Band 1|Gain") : std::string(); };
    const auto rows = buildMappingRows(st, options);

    const auto* p = find(rows, "bd1");
    REQUIRE(p != nullptr);
    CHECK(p->action == MapAction::Param);
    CHECK(p->actionText == "Parámetro de plugin");
    CHECK(p->target == "1 · Voz › EQ › Band 1 › Gain");
    CHECK(p->options == "20 % a 80 %, invertido");
    CHECK(p->hasOptions);
    CHECK(p->channel == ChannelId{1});
    CHECK(p->plugin == PluginId{1});

    const auto* b = find(rows, "bd2");
    CHECK(b->actionText == "Bypass de plugin");
    CHECK(b->target == "2 · Bajo › Comp");
    CHECK(b->options == "Activa desde 64"); // un CC es on/off por umbral
    CHECK(b->channel == ChannelId{2});

    const auto* m = find(rows, "bd3");
    CHECK(m->actionText == "Mute de canal");
    CHECK(m->target == "2 · Bajo");
    CHECK(m->options == "Alterna"); // una nota alterna
    CHECK(m->channel == ChannelId{2});

    CHECK(find(rows, "bd4")->actionText == "Cue anterior");
    CHECK(find(rows, "bd4")->target == "Lista de cues");
    const auto* pan = find(rows, "bd5");
    CHECK(pan->kind == MappingRow::Kind::Panic);
    CHECK(pan->assigned);
    CHECK(pan->source == MapSource::Note);
    CHECK(find(rows, "panic") == nullptr); // con un pánico asignado ya no hay hueco

    const auto* dead = find(rows, "bd6");
    CHECK(dead->broken);
    CHECK(dead->target == "Plugin borrado");
    // Sin nombre del plugin: «parámetro N»
    CHECK(buildMappingRows(st).at(0).kind == MappingRow::Kind::Panic);
    const auto plain = buildMappingRows(st);
    CHECK(find(plain, "bd1")->target == "1 · Voz › EQ › parámetro 1001");
}

TEST_CASE("ws114d rows: OSC addresses only inform and only when OSC is on", "[ws114][ws114d][rows]")
{
    auto st = baseState();
    CHECK(find(buildMappingRows(st), "osc:recall") == nullptr);
    st.control.oscEnabled = true;
    st.control.oscPort = 9000;
    const auto rows = buildMappingRows(st);
    for (const auto* id : {"osc:recall", "osc:step", "osc:param"})
    {
        const auto* r = find(rows, id);
        REQUIRE(r != nullptr);
        CHECK(r->kind == MappingRow::Kind::Osc);
        CHECK(r->source == MapSource::Remote);
        CHECK(r->readOnly);
        CHECK(r->detail.find("OSC UDP 9000") == 0);
        CHECK(opsToLearn(*r).empty());
        CHECK(opsToRemove(*r).empty());
    }
    CHECK(find(rows, "osc:recall")->detail.find("/ws/snapshot/recall") != std::string::npos);
    CHECK(rows.back().id == "osc:param"); // las direcciones van al final
}

TEST_CASE("ws114d rows: learning and capturing flags and the last value of a source", "[ws114][ws114d][rows]")
{
    auto st = baseState();
    st.control.bindings = {binding(1, MidiSourceKind::ControlChange, 0, 7, param(1, 1001))};
    MidiActivityTracker activity;
    CHECK(activity.observe(MidiActivity{MidiSourceKind::ControlChange, 3, 7, 64, 5}));
    CHECK_FALSE(activity.observe(MidiActivity{MidiSourceKind::ControlChange, 3, 7, 64, 5})); // el mismo no es nuevo
    CHECK(activity.observe(MidiActivity{MidiSourceKind::ControlChange, 3, 7, 100, 9}));
    MappingBuildOptions options;
    options.learningRow = "sn2:pc";
    options.capturingRow = "sn1:key";
    options.activity = &activity;
    const auto rows = buildMappingRows(st, options);
    CHECK(find(rows, "sn2:pc")->learning);
    CHECK_FALSE(find(rows, "sn1:pc")->learning);
    CHECK(find(rows, "sn1:key")->capturing);
    CHECK(find(rows, "bd1")->lastValue == "100"); // omni: vale el canal 3
    CHECK(find(rows, "sn1:pc")->lastValue.empty());
}

TEST_CASE("ws114d activity: values per source, omni and channel, bounded", "[ws114][ws114d][activity]")
{
    MidiActivityTracker t;
    CHECK_FALSE(t.observe(std::nullopt));
    CHECK(t.observe(MidiActivity{MidiSourceKind::ControlChange, 1, 7, 10, 0}));
    CHECK(t.observe(MidiActivity{MidiSourceKind::ControlChange, 2, 7, 20, 0}));
    CHECK(t.observe(MidiActivity{MidiSourceKind::Note, 10, 36, 90, 0}));
    CHECK(t.observe(MidiActivity{MidiSourceKind::ProgramChange, 1, 5, 0, 0}));
    CHECK(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 1, 7, std::nullopt}) == 10);
    CHECK(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 2, 7, std::nullopt}) == 20);
    CHECK(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 0, 7, std::nullopt}) == 20); // omni: el último
    CHECK_FALSE(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 3, 7, std::nullopt}).has_value());
    CHECK(t.textFor(MidiSource{MidiSourceKind::Note, 10, 36, std::nullopt}) == "90");
    CHECK(t.textFor(MidiSource{MidiSourceKind::ProgramChange, 1, 5, std::nullopt}).empty()); // un PC no lleva valor
    for (int i = 0; i < 200; ++i)
        t.observe(MidiActivity{MidiSourceKind::ControlChange, 1, i % 128, i, i});
    // Sólo se recuerdan los 64 orígenes más recientes (los números 8 a 71): el 71 sigue y el 3 ya no.
    CHECK(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 1, 71, std::nullopt}) == 199);
    CHECK(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 1, 8, std::nullopt}).has_value());
    CHECK_FALSE(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 1, 3, std::nullopt}).has_value());
    t.clear();
    CHECK_FALSE(t.valueFor(MidiSource{MidiSourceKind::ControlChange, 1, 3, std::nullopt}).has_value());
}

// ---- Filtro y textos ------------------------------------------------------------------------------------------------

TEST_CASE("ws114d filter: text without accents, source, channel and unassigned", "[ws114][ws114d][filter]")
{
    auto st = baseState();
    st.control.bindings = {binding(1, MidiSourceKind::ControlChange, 1, 7, param(1, 1001)),
                           binding(2, MidiSourceKind::Note, 10, 40, mute(2)),
                           binding(3, MidiSourceKind::Note, 10, 36, panicAction())};
    const auto all = buildMappingRows(st);

    MappingFilter f;
    CHECK(filterMappingRows(all, f).size() == all.size());
    CHECK_FALSE(f.active());

    f.text = "PANICO"; // sin tildes ni mayúsculas
    auto shown = filterMappingRows(all, f);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].id == "bd3");

    f = {};
    f.text = "estrofa";
    shown = filterMappingRows(all, f);
    CHECK(ids(shown) == std::vector<std::string>{"sn2:pc", "sn2:key"});

    f = {};
    f.source = MapSource::Note;
    CHECK(ids(filterMappingRows(all, f)) == std::vector<std::string>{"bd3", "bd2"}); // el pánico va primero
    f.source = MapSource::Key;
    CHECK(ids(filterMappingRows(all, f)) == std::vector<std::string>{"sn1:key", "sn2:key", "sn3:key"});
    f.source = MapSource::ProgramChange; // el hueco del pánico no tiene fuente: no entra
    shown = filterMappingRows(buildMappingRows(baseState()), f);
    CHECK(ids(shown) == std::vector<std::string>{"sn1:pc", "sn2:pc", "sn3:pc"});

    f = {};
    f.channel = ChannelId{2}; // sólo lo que apunta a ese canal
    CHECK(ids(filterMappingRows(all, f)) == std::vector<std::string>{"bd2"});
    f.channel = ChannelId{1};
    CHECK(ids(filterMappingRows(all, f)) == std::vector<std::string>{"bd1"});

    f = {};
    f.showUnassigned = false;
    shown = filterMappingRows(all, f);
    CHECK(f.active());
    CHECK(std::all_of(shown.begin(), shown.end(), [](const MappingRow& r) { return r.assigned; }));
    CHECK(find(shown, "sn1:pc") != nullptr);
    CHECK(find(shown, "sn2:pc") == nullptr);
}

TEST_CASE("ws114d texts: counts, empty text and no double-encoded accents", "[ws114][ws114d][texts]")
{
    auto st = baseState();
    const auto none = buildMappingRows(baseState());
    CHECK(mappingCountText(none, none) == "2 asignaciones"); // el PC de sn1 y la tecla de sn3
    st.snapshots[0].trigger.reset();
    const auto one = buildMappingRows(st);
    CHECK(mappingCountText(one, one) == "1 asignación");
    st.snapshots[2].keyTrigger.clear();
    const auto zero = buildMappingRows(st);
    CHECK(mappingCountText(zero, zero) == "Sin asignaciones");
    MappingFilter f;
    f.showUnassigned = false;
    const auto shown = filterMappingRows(none, f);
    CHECK(mappingCountText(none, shown) == "2 asignaciones · se ven 2 de 7 filas");
    CHECK(mappingEmptyText(f) == "Ninguna fila coincide con el filtro.");
    CHECK(mappingEmptyText({}) == "Aún no hay nada que asignar.");

    // Ningún texto sale con doble codificación (UTF-8 leído como Latin-1 deja una «Ã»).
    st = baseState();
    st.control.oscEnabled = true;
    st.control.bindings = {binding(1, MidiSourceKind::ControlChange, 1, 7, param(1, 1001)),
                           binding(2, MidiSourceKind::Note, 10, 36, panicAction())};
    for (const auto& r : buildMappingRows(st))
        for (const auto* text : {&r.sourceText, &r.detail, &r.actionText, &r.target, &r.options})
        {
            INFO(r.id << ": " << *text);
            CHECK(text->find("\xc3\x83") == std::string::npos);
        }
    for (const auto& c : addActionChoices())
    {
        CHECK(c.text.find("\xc3\x83") == std::string::npos);
        CHECK(c.hint.find("\xc3\x83") == std::string::npos);
    }
}

TEST_CASE("ws114d header: device, last message and the learning line", "[ws114][ws114d][header]")
{
    auto st = baseState();
    const std::vector<MidiDeviceInfo> devices = {{"dev-1", "Pedalera USB"}};
    auto h = describeMappingHeader(st, devices, true, false);
    CHECK(h.indicator == MidiIndicator::Idle);
    CHECK(h.device.find("Sin dispositivo MIDI") == 0);
    CHECK(h.lastLine == "Aún no ha llegado ningún mensaje MIDI.");
    CHECK(h.learnLine.empty());

    st.control.midiDevice = "dev-1";
    st.control.midiOpen = true;
    st.control.lastMessage = MidiActivity{MidiSourceKind::ControlChange, 1, 7, 64, 0};
    st.control.learnArmed = true;
    h = describeMappingHeader(st, devices, true, true);
    CHECK(h.indicator == MidiIndicator::Ok);
    CHECK(h.device == "Conectado: Pedalera USB");
    CHECK(h.lastLine == "Último mensaje: CC 7 · canal 1 · valor 64");
    CHECK(h.learnLine.find("Esperando MIDI") == 0);
    CHECK(describeMappingHeader(st, devices, true, false).learnLine.find("aprendizaje") != std::string::npos);
    CHECK(describeMappingHeader(st, devices, false, false).indicator == MidiIndicator::Warning);

    CHECK(describeMidiActivity({MidiSourceKind::ProgramChange, 1, 5, 0, 0}) == "PC 5 · canal 1");
    CHECK(describeMidiActivity({MidiSourceKind::Note, 10, 36, 100, 0}) == "Nota 36 · canal 10 · velocidad 100");
}

TEST_CASE("ws114d learn tracker: waits for the arm, ends when it drops and gives up after the grace",
          "[ws114][ws114d][learn]")
{
    MappingLearnTracker t;
    CHECK_FALSE(t.active());
    CHECK_FALSE(t.update(false, 0));
    t.start("sn2:pc", 1000);
    CHECK(t.target() == "sn2:pc");
    CHECK_FALSE(t.update(false, 1100)); // el delta que arma aún no llegó
    CHECK(t.active());
    CHECK_FALSE(t.update(true, 1200));
    CHECK(t.update(false, 1300)); // llegó el mensaje (o se canceló)
    CHECK_FALSE(t.active());

    t.start("bd3", 5000);
    CHECK_FALSE(t.update(false, 5000 + MappingLearnTracker::kArmGraceMs - 1));
    CHECK(t.update(false, 5000 + MappingLearnTracker::kArmGraceMs)); // nunca se armó: se rinde
    t.start("panic", 9000);
    t.cancel();
    CHECK_FALSE(t.active());
}

TEST_CASE("ws114d show: the table is read only with SHOW or without a link", "[ws114][ws114d][show]")
{
    CHECK(mappingEditable(false, true));
    CHECK_FALSE(mappingEditable(true, true));
    CHECK_FALSE(mappingEditable(false, false));
    CHECK(mappingLockText(false, true).empty());
    CHECK(mappingLockText(true, true).find("SHOW") != std::string::npos);
    CHECK(mappingLockText(true, true).find("pánico") != std::string::npos); // dice qué sigue funcionando
    CHECK_FALSE(mappingLockText(false, false).empty());
    // Aprender, añadir, editar y quitar son los comandos bloqueados; el pánico y el recall, no.
    const ShowModePolicy show(true);
    for (const auto c : {RackCommand::MidiLearn, RackCommand::AddBinding, RackCommand::UpdateBinding,
                         RackCommand::RemoveBinding, RackCommand::SetSnapshotKeyTrigger})
        CHECK_FALSE(show.isAllowed(c));
    for (const auto c : {RackCommand::SetPanic, RackCommand::RecallSnapshot})
        CHECK(show.isAllowed(c));
}

// ---- Validación -----------------------------------------------------------------------------------------------------

TEST_CASE("ws114d validation: sources and actions", "[ws114][ws114d][validate]")
{
    CHECK(isValidMidiSource({MidiSourceKind::ControlChange, 0, 127, std::nullopt}));
    CHECK(isValidMidiSource({MidiSourceKind::ControlChange, 16, 0, std::nullopt}));
    CHECK_FALSE(isValidMidiSource({MidiSourceKind::ControlChange, 17, 0, std::nullopt}));
    CHECK_FALSE(isValidMidiSource({MidiSourceKind::ControlChange, -1, 0, std::nullopt}));
    CHECK_FALSE(isValidMidiSource({MidiSourceKind::Note, 1, 128, std::nullopt}));
    CHECK(isValidMidiSource({MidiSourceKind::ProgramChange, 1, 5, 16383}));
    CHECK_FALSE(isValidMidiSource({MidiSourceKind::ProgramChange, 1, 5, 16384}));
    CHECK_FALSE(isValidMidiSource({MidiSourceKind::ControlChange, 1, 5, 3})); // el banco sólo es del Program Change

    CHECK(isValidBindingAction(recall(1)));
    CHECK_FALSE(isValidBindingAction(recall(0)));
    CHECK(isValidBindingAction(step(1)));
    CHECK(isValidBindingAction(step(-1)));
    CHECK_FALSE(isValidBindingAction(step(0)));
    CHECK(isValidBindingAction(param(1, 0, 0.0f, 1.0f)));
    CHECK_FALSE(isValidBindingAction(param(0, 1)));
    CHECK_FALSE(isValidBindingAction(param(1, 1, -0.1f, 1.0f)));
    CHECK_FALSE(isValidBindingAction(param(1, 1, 0.0f, 1.5f)));
    CHECK_FALSE(isValidBindingAction(param(1, 1, std::numeric_limits<float>::quiet_NaN(), 1.0f)));
    CHECK(isValidBindingAction(param(1, 1, 1.0f, 0.0f))); // min > max se admite: es otra forma de invertir
    CHECK(isValidBindingAction(bypass(1)));
    CHECK_FALSE(isValidBindingAction(bypass(0)));
    CHECK(isValidBindingAction(mute(1)));
    CHECK_FALSE(isValidBindingAction(mute(0)));
    CHECK(isValidBindingAction(panicAction()));
}

// ---- Órdenes --------------------------------------------------------------------------------------------------------

TEST_CASE("ws114d ops: learn and remove per kind of row", "[ws114][ws114d][ops]")
{
    auto st = baseState();
    st.control.bindings = {binding(5, MidiSourceKind::ControlChange, 1, 7, param(1, 1001, 0.1f, 0.9f)),
                           binding(6, MidiSourceKind::Note, 10, 36, panicAction())};
    const auto rows = buildMappingRows(st);

    auto ops = opsToLearn(*find(rows, "sn2:pc"));
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::LearnSnapshot);
    CHECK(ops[0].snapshot == SnapshotId{2});

    ops = opsToLearn(*find(rows, "bd6")); // pánico: el aprendizaje del pánico sustituye al que hubiera
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::LearnPanic);

    ops =
        opsToLearn(*find(rows, "bd5")); // re-aprender un binding: la misma acción, quitando el viejo al llegar el nuevo
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::LearnBinding);
    CHECK(ops[0].action == param(1, 1001, 0.1f, 0.9f));
    CHECK(ops[0].replace == 5u);
    CHECK(ops[0].label.find("Parámetro de plugin") == 0);

    CHECK(opsToLearn(*find(rows, "sn1:key")).empty()); // la tecla se captura, no se aprende

    ops = opsToRemove(*find(rows, "sn1:pc"));
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::ClearTrigger); // sólo el disparador propio, no los bindings
    CHECK(opsToRemove(*find(rows, "sn2:pc")).empty());   // el hueco no tiene nada que quitar
    ops = opsToRemove(*find(rows, "sn3:key"));
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::ClearKey);
    CHECK(opsToRemove(*find(rows, "sn1:key")).empty());
    ops = opsToRemove(*find(rows, "bd5"));
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::RemoveBinding);
    CHECK(ops[0].bindingId == 5u);
    ops = opsToRemove(*find(rows, "bd6"));
    CHECK(ops[0].bindingId == 6u);
}

TEST_CASE("ws114d ops: range and key edits", "[ws114][ws114d][ops]")
{
    auto st = baseState();
    st.control.bindings = {binding(5, MidiSourceKind::ControlChange, 1, 7, param(1, 1001)),
                           binding(6, MidiSourceKind::ControlChange, 1, 8, mute(1))};
    const auto rows = buildMappingRows(st);
    auto ops = opsToSetRange(*find(rows, "bd5"), 0.25f, 0.75f, true);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::UpdateBinding);
    CHECK(ops[0].bindingId == 5u);
    REQUIRE(ops[0].newAction.has_value());
    CHECK(ops[0].newAction->min == 0.25f);
    CHECK(ops[0].newAction->max == 0.75f);
    CHECK(ops[0].newAction->inverted);
    CHECK(ops[0].newAction->param == param(1, 1001).param);
    CHECK(opsToSetRange(*find(rows, "bd5"), -1.0f, 0.75f, false).empty()); // fuera de rango
    CHECK(opsToSetRange(*find(rows, "bd6"), 0.0f, 1.0f, false).empty());   // un mute no tiene rango
    CHECK(opsToSetRange(*find(rows, "sn1:pc"), 0.0f, 1.0f, false).empty());

    ops = opsToSetKey(*find(rows, "sn2:key"), "F5");
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::SetKey);
    CHECK(ops[0].snapshot == SnapshotId{2});
    CHECK(ops[0].text == "F5");
    CHECK(opsToSetKey(*find(rows, "sn2:key"), "").empty());
    CHECK(opsToSetKey(*find(rows, "sn2:pc"), "F5").empty());
}

TEST_CASE("ws114d ops: applied to the simulated engine they learn, add, update and remove",
          "[ws114][ws114d][ops][mock]")
{
    auto mock = makeMock();
    const auto snapshotCount = mock->state().snapshots.size();
    REQUIRE(snapshotCount >= 3);
    const auto build = [&] { return buildMappingRows(mock->state()); };

    // Aprender el Program Change del tercer snapshot con la orden que genera la fila. La demo trae un Program Change en
    // cada snapshot: se quita primero (por la orden de «Quitar» de su fila) para que la fila sea un hueco.
    const auto third = "sn" + std::to_string(mock->state().snapshots[2].id.value) + ":pc";
    REQUIRE(applyMappingOp(*mock, opsToRemove(*find(build(), third)).front()) == CommandResult::Ok);
    CHECK_FALSE(mock->state().snapshots[2].trigger.has_value());
    const auto row = *find(build(), third);
    REQUIRE_FALSE(row.assigned);
    REQUIRE(applyMappingOp(*mock, opsToLearn(row).front()) == CommandResult::Ok);
    CHECK(mock->state().control.learnArmed);
    mock->update(0.1);
    mock->update(0.2);
    CHECK_FALSE(mock->state().control.learnArmed);
    const auto learned = build();
    CHECK(find(learned, third) == nullptr); // el hueco pasó a ser un binding
    REQUIRE_FALSE(mock->state().control.bindings.empty());

    // Añadir a mano un CC a mute, cambiarle el origen por la acción y quitarlo.
    const auto channel = mock->state().channels[0].id;
    MappingOp add;
    add.kind = MappingOp::Kind::AddBinding;
    add.source = MidiSource{MidiSourceKind::ControlChange, 1, 30, std::nullopt};
    add.action = mute(channel.value);
    add.label = "Mute";
    REQUIRE(applyMappingOp(*mock, add) == CommandResult::Ok);
    const auto id = mock->state().control.bindings.back().id;
    CHECK(applyMappingOp(*mock, MappingOp{.kind = MappingOp::Kind::RemoveBinding, .bindingId = id}) ==
          CommandResult::Ok);
    CHECK(applyMappingOp(*mock, MappingOp{.kind = MappingOp::Kind::RemoveBinding, .bindingId = id}) ==
          CommandResult::NotFound);

    // Una acción con destino que no existe se rechaza.
    add.action = mute(999);
    CHECK(applyMappingOp(*mock, add) == CommandResult::NotFound);
    add.action = mute(channel.value);
    add.source.number = 200;
    CHECK(applyMappingOp(*mock, add) == CommandResult::Invalid);

    // Con SHOW nada de esto se edita.
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    add.source.number = 31;
    CHECK(applyMappingOp(*mock, add) == CommandResult::Locked);
    CHECK(applyMappingOp(*mock, opsToLearn(row).front()) == CommandResult::Locked);
    CHECK(applyMappingOp(*mock, MappingOp{.kind = MappingOp::Kind::RemoveBinding, .bindingId = 1}) ==
          CommandResult::Locked);
}

// ---- Reparto de columnas --------------------------------------------------------------------------------------------

TEST_CASE("ws114d columns: nothing overlaps, buttons keep the touch target and narrow widths use two lines",
          "[ws114][ws114d][columns]")
{
    for (const auto& c : {std::pair{44, 8}, std::pair{56, 12}})
        for (int width = 600; width <= 1900; width += 25)
        {
            INFO("alto " << c.first << " ancho " << width);
            const auto p = planMappingColumns(width, c.first, c.second);
            CHECK(p.learnW >= c.first);
            CHECK(p.removeW >= c.first);
            CHECK(p.rangeW >= c.first);
            CHECK(p.learnX + p.learnW <= width);
            CHECK(p.removeX + p.removeW <= p.learnX);
            CHECK(p.rangeX + p.rangeW <= p.removeX);
            CHECK(p.value.x + p.value.w <= p.rangeX);
            CHECK(p.value.x >= 0);
            const MappingColumns::Span* spans[] = {&p.source, &p.detail, &p.action, &p.target, &p.options};
            for (const auto* s : spans)
            {
                CHECK(s->x >= 0);
                CHECK(s->w >= 0);
                CHECK(s->x + s->w <= p.value.x);
            }
            if (p.wide)
            {
                CHECK(p.textLines == 1);
                for (int i = 0; i + 1 < 5; ++i)
                    CHECK(spans[i]->x + spans[i]->w <= spans[i + 1]->x); // en una línea no se pisan
            }
            else
            {
                CHECK(p.textLines == 2);
                CHECK(p.source.x + p.source.w <= p.detail.x);
                CHECK(p.action.x + p.action.w <= p.target.x);
                CHECK(p.target.x + p.target.w <= p.options.x);
                CHECK(p.source.line == 0);
                CHECK(p.action.line == 1);
            }
        }
    CHECK_FALSE(
        planMappingColumns(1000, 44, 8).wide);   // Normal a 1024 px de ventana: dos líneas (en columnas se cortarían)
    CHECK(planMappingColumns(1250, 44, 8).wide); // Normal a 1280 px: columnas
    CHECK_FALSE(planMappingColumns(1000, 56, 12).wide); // Táctil a 1024 px: dos líneas
    CHECK_FALSE(planMappingColumns(1250, 56, 12).wide); // y a 1280 px (el texto grande pide más sitio por columna)
    CHECK(planMappingColumns(1400, 56, 12).wide);
    // Las columnas de texto suman lo que queda tras los botones (con las separaciones).
    const auto p = planMappingColumns(1400, 44, 8);
    CHECK(p.options.x + p.options.w == p.value.x - 8);
}

// ---- Añadir asignación (borrador) -----------------------------------------------------------------------------------

TEST_CASE("ws114d add: the action list disables the fader with the reason and nothing is ever sent for it",
          "[ws114][ws114d][add]")
{
    const auto choices = addActionChoices();
    REQUIRE(choices.size() == 8);
    const auto it = std::find_if(choices.begin(), choices.end(),
                                 [](const MapActionChoice& c) { return c.action == MapAction::Fader; });
    REQUIRE(it != choices.end());
    CHECK_FALSE(it->enabled);
    CHECK(it->disabledReason == "En la 1.1");
    CHECK(it == choices.end() - 1);
    for (const auto& c : choices)
        if (c.action != MapAction::Fader)
            CHECK(c.enabled);

    MappingDraft d;
    d.action = MapAction::Fader;
    d.channel = ChannelId{1};
    d.number = 7;
    CHECK_FALSE(draftAction(d).has_value());
    CHECK(draftProblem(d, baseState(), true) == "El fader llega en la 1.1.");
    CHECK(opsToAdd(d, baseState()).empty());
    CHECK(opsToLearnDraft(d, baseState()).empty());
    CHECK(allowedSourceKinds(MapAction::Fader).empty());
}

TEST_CASE("ws114d add: a draft says what is missing, then builds the learn or add order", "[ws114][ws114d][add]")
{
    const auto st = baseState();
    MappingDraft d;
    d.action = MapAction::Param;
    CHECK(draftProblem(d, st, false) == "Elige el plugin.");
    d.plugin = PluginId{1};
    CHECK(draftProblem(d, st, false) == "Elige el parámetro.");
    d.param = ParamId{1001};
    CHECK(draftProblem(d, st, false).empty());
    CHECK(draftProblem(d, st, true) == "Escribe el número de CC (0 a 127).");
    d.number = 200;
    CHECK(draftProblem(d, st, true) == "El número va de 0 a 127.");
    d.number = 7;
    d.midiChannel = 17;
    CHECK(draftProblem(d, st, true).find("canal MIDI") != std::string::npos);
    d.midiChannel = 3;
    d.kind = MidiSourceKind::ProgramChange; // un PC no sirve para mover un parámetro
    CHECK(draftProblem(d, st, true) == "Este mensaje MIDI no sirve para esa acción.");
    d.kind = MidiSourceKind::ControlChange;
    d.min = 0.25f;
    d.max = 0.75f;
    d.inverted = true;
    CHECK(draftProblem(d, st, true).empty());

    const auto action = draftAction(d);
    REQUIRE(action.has_value());
    CHECK(*action == param(1, 1001, 0.25f, 0.75f, true));
    const auto source = draftSource(d);
    REQUIRE(source.has_value());
    CHECK(*source == MidiSource{MidiSourceKind::ControlChange, 3, 7, std::nullopt});

    auto ops = opsToAdd(d, st);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::AddBinding);
    CHECK(ops[0].action == *action);
    CHECK(ops[0].source == *source);
    CHECK(ops[0].label == "Parámetro de plugin · 1 · Voz › EQ");
    d.label = "Gain voz";
    CHECK(opsToAdd(d, st).front().label == "Gain voz");

    ops = opsToLearnDraft(d, st); // aprender no necesita el origen
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].kind == MappingOp::Kind::LearnBinding);
    CHECK_FALSE(ops[0].replace.has_value());
    d.number.reset();
    CHECK(opsToLearnDraft(d, st).size() == 1);
    CHECK(opsToAdd(d, st).empty());

    // El resto de acciones
    MappingDraft m;
    m.action = MapAction::Mute;
    CHECK(draftProblem(m, st, false) == "Elige el canal.");
    m.channel = ChannelId{2};
    CHECK(draftAction(m) == mute(2));
    MappingDraft b;
    b.action = MapAction::Bypass;
    b.plugin = PluginId{9};
    CHECK(draftProblem(b, st, false) == "Elige el plugin.");
    b.plugin = PluginId{2};
    CHECK(draftAction(b) == bypass(2));
    MappingDraft r;
    r.action = MapAction::RecallSnapshot;
    CHECK(draftProblem(r, st, false) == "Elige el cue.");
    r.snapshot = SnapshotId{2};
    CHECK(draftAction(r) == recall(2));
    MappingDraft n;
    n.action = MapAction::PreviousSnapshot;
    CHECK(draftAction(n) == step(-1));
    n.action = MapAction::NextSnapshot;
    CHECK(draftAction(n) == step(1));
    MappingDraft p;
    p.action = MapAction::Panic;
    CHECK(draftAction(p) == panicAction());
    CHECK(draftProblem(p, st, false).empty());
}

// ---- Captura de tecla (compartida con Cues) -------------------------------------------------------------------------

TEST_CASE("ws114d key capture: the same rule as Cues decides every press", "[ws114][ws114d][key]")
{
    auto st = baseState();
    st.snapshots[2].keyTrigger = "F6";
    using Step = KeyCaptureStep::Kind;
    const SnapshotId self{2};
    const auto chord = [](Key k, bool primary = false) { return KeyChord{k, primary, false, false}; };

    CHECK(stepKeyCapture(st, self, chord(Key::Escape)).kind == Step::Cancel);
    CHECK(stepKeyCapture(st, self, chord(Key::Backspace)).kind == Step::Clear);
    CHECK(stepKeyCapture(st, self, chord(Key::Backspace, true)).kind != Step::Clear); // con modificador ya no quita
    const auto reserved = stepKeyCapture(st, self, KeyChord{Key::Space, true, false, false});
    CHECK(reserved.kind == Step::Reject);
    CHECK_FALSE(reserved.reason.empty());
    const auto conflict = stepKeyCapture(st, self, chord(functionKey(6)));
    CHECK(conflict.kind == Step::Conflict);
    CHECK(conflict.assessment.other == SnapshotId{3});
    CHECK(stepKeyCapture(st, SnapshotId{3}, chord(functionKey(6))).kind == Step::Same);
    const auto ok = stepKeyCapture(st, self, chord(functionKey(5)));
    CHECK(ok.kind == Step::Assign);
    CHECK(ok.assessment.text == "F5");
}

TEST_CASE("ws114d mock: a simulated CC moves the parameter, toggles bypass and mute like the engine",
          "[ws114][ws114d][mock]")
{
    auto mock = makeMock();
    const auto& st = mock->state();
    REQUIRE_FALSE(st.channels.empty());
    const auto channel = st.channels[0].id;
    REQUIRE_FALSE(st.channels[0].slots.empty());
    const auto plugin = st.channels[0].slots[0].id;
    const auto detail = mock->pluginDetail(plugin);
    REQUIRE_FALSE(detail.params.empty());
    const auto target = detail.params[0].id;

    REQUIRE(mock->addBinding({MidiSourceKind::ControlChange, 1, 7, std::nullopt},
                             param(plugin.value, target.value, 0.0f, 0.5f), "p") == CommandResult::Ok);
    REQUIRE(mock->addBinding({MidiSourceKind::ControlChange, 1, 8, std::nullopt}, mute(channel.value), "m") ==
            CommandResult::Ok);
    REQUIRE(mock->addBinding({MidiSourceKind::Note, 10, 40, std::nullopt}, bypass(plugin.value), "b") ==
            CommandResult::Ok);

    mock->simulateMidi({MidiSourceKind::ControlChange, 1, 7, 127, 0});
    const auto after = mock->pluginDetail(plugin);
    CHECK(after.params[0].value == 0.5f); // 127/127 en el rango 0 a 0.5
    CHECK(mock->state().control.lastMessage.has_value());
    CHECK(mock->state().control.lastMessage->number == 7);

    mock->simulateMidi({MidiSourceKind::ControlChange, 1, 8, 127, 0});
    CHECK(mock->state().channels[0].mute);
    mock->simulateMidi({MidiSourceKind::ControlChange, 1, 8, 0, 0});
    CHECK_FALSE(mock->state().channels[0].mute);

    const bool before = mock->state().channels[0].slots[0].bypass;
    mock->simulateMidi({MidiSourceKind::Note, 10, 40, 100, 0}); // una nota alterna
    CHECK(mock->state().channels[0].slots[0].bypass == !before);
}
