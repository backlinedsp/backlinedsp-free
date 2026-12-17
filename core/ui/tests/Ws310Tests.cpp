// WS-310 (l): los textos de Cues y Mapping (lógica pura) salen del catálogo. Cada clave que usa el código del grupo
// existe en `es` y en `en`; el español sale carácter a carácter como antes en todas las variantes de cada plantilla;
// con `qps-ploc` los textos del grupo salen entre ⟦ ⟧; con `en` no queda español (un texto de muestra). Cada test fija
// el idioma él mismo y el guardián lo restaura a `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/MappingLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
// Archivos del grupo de WS-310 que quedan sin texto en español escrito (relativos a la raíz del repositorio). Los
// nombres de cue, canal, plugin, parámetro y dispositivo MIDI son datos; «Cue N» (nombre por defecto que se guarda en
// la sesión) y las direcciones OSC son literales declarados (ADR-0019 §10 y §11).
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/rack/SnapshotLogic.cpp",
    "core/ui/src/rack/SnapshotDiffLogic.cpp",
    "core/ui/src/rack/MappingLogic.cpp",
    "core/ui/src/rack/SettingsLogic.cpp",
    "core/ui/src/SnapshotsView.cpp",
    "core/ui/src/MappingView.cpp",
    "core/ui/src/MappingPanels.cpp",
    "core/ui/include/backlinedsp/ui/SnapshotsView.h",
    "core/ui/include/backlinedsp/ui/MappingView.h",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Un texto con la marca de `qps-ploc` y el relleno `~`: distingue un texto pseudotraducido de una clave que falta.
void checkPseudo(const std::string& text)
{
    INFO(text);
    CHECK(text.rfind("\xE2\x9F\xA6", 0) == 0); // «⟦»
    CHECK(text.find('~') != std::string::npos);
}

struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

/// Dos canales ("Voz" con un plugin, "Bajo"), dos cues ("Intro" con Program Change y tecla, "Cue 2" sin nada).
RackState sampleState()
{
    RackState s;
    ChannelView c1;
    c1.id = ChannelId{1};
    c1.name = "Voz";
    SlotView slot;
    slot.id = PluginId{1};
    slot.label = "EQ voz";
    c1.slots.push_back(slot);
    ChannelView c2;
    c2.id = ChannelId{2};
    c2.name = "Bajo";
    s.channels = {c1, c2};
    SnapshotView a;
    a.id = SnapshotId{1};
    a.name = "Intro";
    a.trigger = MidiProgramChange{1, 0};
    a.keyTrigger = "F5";
    SnapshotView b;
    b.id = SnapshotId{2};
    b.name = "Cue 2";
    s.snapshots = {a, b};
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

/// Estado con un binding de cada clase de acción y el OSC encendido.
RackState mappingState(int oscPort = 9000)
{
    auto s = sampleState();
    ControlAction param;
    param.kind = ControlActionKind::SetParam;
    param.param = {PluginId{1}, ParamId{5}};
    param.min = 0.1f;
    param.max = 0.9f;
    ControlAction bypass;
    bypass.kind = ControlActionKind::SetBypass;
    bypass.plugin = PluginId{1};
    ControlAction mute;
    mute.kind = ControlActionKind::SetMute;
    mute.channel = ChannelId{2};
    ControlAction previous;
    previous.kind = ControlActionKind::StepSnapshot;
    previous.step = -1;
    ControlAction gone;
    gone.kind = ControlActionKind::RecallSnapshot;
    gone.snapshot = SnapshotId{99};
    ControlAction panic;
    panic.kind = ControlActionKind::Panic;
    s.control.bindings = {binding(1, MidiSourceKind::ControlChange, 1, 7, param),
                          binding(2, MidiSourceKind::ControlChange, 1, 20, bypass),
                          binding(3, MidiSourceKind::Note, 10, 40, mute),
                          binding(4, MidiSourceKind::Note, 10, 41, previous),
                          binding(5, MidiSourceKind::ProgramChange, 1, 3, gone),
                          binding(6, MidiSourceKind::Note, 10, 0, panic)};
    s.control.oscEnabled = true;
    s.control.oscPort = oscPort;
    return s;
}

const MappingRow* rowById(const std::vector<MappingRow>& rows, const std::string& id)
{
    for (const auto& r : rows)
        if (r.id == id)
            return &r;
    return nullptr;
}

/// Dos canales con un plugin de dos parámetros (como Ws081LogicTests) para el diff.
RackState diffState()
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
        vp.params = {{ParamId{1}, 0.50f, 0, "Gain"}, {ParamId{2}, 0.25f, 4, ""}};
        s.live.plugins.push_back(vp);
    }
    s.channels[1].sends.push_back({makeNodeId(NodeSpace::Host, 7), "-> Bus FX", false});
    s.live.sends.push_back({makeNodeId(NodeSpace::Host, 7), -12.0f, false});
    return s;
}
} // namespace

TEST_CASE("ws310 l claves: toda clave que usa el codigo del grupo existe en es y en en", "[ws310][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex literal(R"re("(app\.(?:cues|mapping)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        REQUIRE_FALSE(text.empty());
        for (auto it = std::sregex_iterator(text.begin(), text.end(), literal); it != std::sregex_iterator(); ++it)
            keys.insert((*it)[1]);
    }
    CHECK(keys.size() >= 150);
    const LanguageGuard guard;
    for (const char* lang : {"es", "en"})
    {
        REQUIRE(i18n::setLanguage(lang));
        for (const auto& key : keys)
        {
            INFO(lang << " " << key);
            // Una clave con plural (`app.cues.changes`) existe como `_one` / `_other`.
            CHECK((i18n::has(key) || i18n::has(key + "_other")));
        }
    }
}

TEST_CASE("ws310 l catalogo: ninguna clave ni valor de Cues y Mapping dice snapshot", "[ws310][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    for (const char* file : {"i18n/app/es.json", "i18n/app/en.json"})
    {
        std::ifstream in(root / file, std::ios::binary);
        REQUIRE(in.good());
        int seen = 0;
        for (std::string line; std::getline(in, line);)
        {
            if (line.find("\"app.cues.") != 2 && line.find("\"app.mapping.") != 2)
                continue;
            ++seen;
            std::string lower = line;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            INFO(file << ": " << line);
            CHECK(lower.find("snapshot") == std::string::npos);
            CHECK(lower.find("snap ") == std::string::npos);
        }
        CHECK(seen >= 290);
    }
}

TEST_CASE("ws310 l lint: no queda texto en espanol escrito en el codigo del grupo", "[ws310][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    // Literales que sí pueden quedar: el nombre por defecto que se guarda en la sesión, ids de fila y de comando,
    // direcciones OSC (las configura el usuario en su consola) y símbolos.
    const std::set<std::string> allowed = {"Cue ", "sn", "ch", "pl", "pa", "none", "more", "panic", "—"};
    const std::vector<std::string> words = {"Sin asignar", "Cancelar",     "Aprender",  "Quitar",    "Aceptar",
                                            "Recall",      "Disparadores", "Recuperar", "Pánico",    "Cue ",
                                            "Rango",       "Filtrar",      "Añadir",    "Reasignar", "Tecla",
                                            "Canal",       "Plugin",       "parámetro", "Sin tecla", "Esc cancela"};
    for (const auto& file : kGroupFiles)
    {
        // SettingsLogic.cpp tiene más texto: es del grupo m. Sólo se comprueban sus cuatro estados MIDI de Mapping.
        if (file.find("SettingsLogic") != std::string::npos)
            continue;
        const auto text = readAll(root / file);
        std::size_t i = 0;
        while (i < text.size())
        {
            const char c = text[i];
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
            {
                while (i < text.size() && text[i] != '\n')
                    ++i;
                continue;
            }
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
            {
                const auto end = text.find("*/", i + 2);
                i = end == std::string::npos ? text.size() : end + 2;
                continue;
            }
            if (c == '\'' && i + 2 < text.size())
            {
                i += text[i + 1] == '\\' ? 4 : 3;
                continue;
            }
            if (c != '"')
            {
                ++i;
                continue;
            }
            std::string lit;
            for (++i; i < text.size() && text[i] != '"'; ++i)
            {
                if (text[i] == '\\' && i + 1 < text.size())
                    lit += text[i++];
                lit += text[i];
            }
            ++i;
            if (allowed.count(lit) != 0 || lit.rfind("app.", 0) == 0 || lit.rfind("/ws/", 0) == 0 ||
                lit.rfind("backlinedsp/", 0) == 0 || lit.size() < 3)
                continue;
            for (const auto& w : words)
            {
                INFO(file << ": «" << lit << "»");
                CHECK(lit.find(w) == std::string::npos);
            }
        }
    }
}

TEST_CASE("ws310 l es: textos de los cues sin cambios respecto a antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    CHECK(triggerText(std::nullopt) == "Sin Program Change");
    CHECK(triggerText(MidiProgramChange{3, 12}) == "Program Change: canal 3, programa 12");
    CHECK(triggerShortText(std::nullopt).empty());
    CHECK(triggerShortText(MidiProgramChange{3, 12}) == "PC 3:12");
    CHECK(cueLabel(4, "Cue 4") == "Cue 4");
    CHECK(cueLabel(4, "Estribillo") == "Cue 4: Estribillo");
    CHECK(cueLabel(4, "Cue 5") == "Cue 4: Cue 5");
    const auto s = sampleState();
    CHECK(snapshotCountText(s) == "Cues (2)");
    CHECK(snapshotCountText(RackState{}) == "Cues (0)");
    CHECK(snapshotKeyText("", false) == "Sin tecla");
    CHECK(snapshotKeyText("F5", false) == "F5");

    // Teclas: ilegible, reservada, en uso por otro cue.
    CHECK(assessSnapshotKey(s, SnapshotId{2}, KeyChord{}).reason == "Esa tecla no se puede usar como disparador.");
    const auto reserved = parseKeyChord("ctrl+Space");
    REQUIRE(reserved);
    CHECK(assessSnapshotKey(s, SnapshotId{2}, *reserved).reason ==
          keyChordLabel(*reserved) +
              " está reservada por la app. Prueba con una tecla de función (F1 a F12) o una letra.");
    const auto f5 = parseKeyChord("F5");
    REQUIRE(f5);
    const auto inUse = assessSnapshotKey(s, SnapshotId{2}, *f5);
    REQUIRE(inUse.verdict == KeyVerdict::InUse);
    CHECK(keyInUseText(inUse) == "Ya la usa 1 · Intro: ¿reasignar?");
}

TEST_CASE("ws310 l es: textos de las diferencias entre cues sin cambios respecto a antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    // changesText y recallButtonText: 0, 1 y varios.
    CHECK(changesText(0) == "0 cambios");
    CHECK(changesText(1) == "1 cambio");
    CHECK(changesText(12) == "12 cambios");
    CHECK(recallButtonText(0) == "Recall");
    CHECK(recallButtonText(1) == "Recall (1 cambio)");
    CHECK(recallButtonText(12) == "Recall (12 cambios)");

    auto s = diffState();
    auto target = s.live;
    // Mute, fader, bypass, parámetros (uno y dos, con nombre y sin él).
    target.channels[0].mute = true;
    target.channels[0].gainDb = 2.0f;
    target.plugins[0].bypass = true;
    target.plugins[1].params[0].value = 0.80f;
    target.plugins[1].params[1].value = 1.00f;
    target.plugins[0].params[0].value = 0.60f;
    auto diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 1);
    const auto& items = diff.channels[0].items;
    REQUIRE(items.size() == 5);
    CHECK(items[0].chip == "mute");
    CHECK(items[1].chip == "fader +2,0 dB");
    REQUIRE(items[1].details.size() == 1);
    CHECK(items[1].details[0] == "Fader  +0,0 dB → +2,0 dB");
    CHECK(items[2].chip == "bypass EQ voz");
    CHECK(items[3].chip == "1 parámetro");
    REQUIRE(items[3].details.size() == 1);
    CHECK(items[3].details[0] == "Gain  50 % → 60 %  (+10 pt)");
    CHECK(items[4].chip == "2 parámetros");
    REQUIRE(items[4].details.size() == 2);
    CHECK(items[4].details[0] == "Gain  50 % → 80 %  (+30 pt)");
    CHECK(items[4].details[1] == "parámetro 2  25 % → 100 %  (+75 pt)");

    // Quitar el mute y activar un plugin que estaba en bypass.
    s.live.channels[0].mute = true;
    s.live.plugins[0].bypass = true;
    target = s.live;
    target.channels[0].mute = false;
    target.plugins[0].bypass = false;
    diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 1);
    CHECK(diff.channels[0].items[0].chip == "sin mute");
    CHECK(diff.channels[0].items[1].chip == "activa EQ voz");

    // Envíos: las cuatro formas del detalle y el chip, uno o varios.
    s = diffState();
    target = s.live;
    target.sends[0].gainDb = -6.0f;
    diff = diffSnapshot(s, target);
    REQUIRE(diff.channels.size() == 1);
    CHECK(diff.channels[0].items[0].chip == "envío");
    CHECK(diff.channels[0].items[0].details[0] == "-> Bus FX  −12,0 dB → −6,0 dB");
    CHECK(chipTexts(diff.channels[0]) == std::vector<std::string>{"1 envío"});
    target.sends[0].mute = true;
    CHECK(diffSnapshot(s, target).channels[0].items[0].details[0] == "-> Bus FX  −12,0 dB → −6,0 dB (mute)");
    s.live.sends[0].mute = true;
    CHECK(diffSnapshot(s, target).channels[0].items[0].details[0] == "-> Bus FX  −12,0 dB (mute) → −6,0 dB (mute)");
    target.sends[0].mute = false;
    CHECK(diffSnapshot(s, target).channels[0].items[0].details[0] == "-> Bus FX  −12,0 dB (mute) → −6,0 dB");
    ChannelDiff many;
    for (int i = 0; i < 3; ++i)
    {
        DiffItem item;
        item.kind = DiffKind::Send;
        item.chip = "envío";
        many.items.push_back(item);
    }
    CHECK(chipTexts(many) == std::vector<std::string>{"3 envíos"});

    // Lo que el cue referencia y la sesión ya no tiene.
    SnapshotValues ghost;
    ghost.channels.push_back({ChannelId{9}, 0.0f, false});
    ValuePlugin vp;
    vp.id = PluginId{8};
    ghost.plugins.push_back(vp);
    diff = diffSnapshot(diffState(), ghost);
    REQUIRE(diff.missing.size() == 2);
    CHECK(diff.missing[0].chip == "falta el canal ch9");
    CHECK(diff.missing[1].chip == "falta el plugin pl8");
}

TEST_CASE("ws310 l es: textos de las filas del Mapping sin cambios respecto a antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    // Fuentes y acciones.
    CHECK(mapSourceLabel(MapSource::ProgramChange) == "Program Change");
    CHECK(mapSourceLabel(MapSource::ControlChange) == "CC");
    CHECK(mapSourceLabel(MapSource::Note) == "Nota");
    CHECK(mapSourceLabel(MapSource::Key) == "Tecla");
    CHECK(mapSourceLabel(MapSource::Remote) == "OSC");
    CHECK(mapSourceChip(MapSource::ProgramChange) == "PC");
    CHECK(mapSourceChip(MapSource::Note) == "Nota");
    CHECK(mapActionLabel(MapAction::RecallSnapshot) == "Recuperar cue");
    CHECK(mapActionLabel(MapAction::NextSnapshot) == "Cue siguiente");
    CHECK(mapActionLabel(MapAction::PreviousSnapshot) == "Cue anterior");
    CHECK(mapActionLabel(MapAction::Panic) == "Pánico");
    CHECK(mapActionLabel(MapAction::Param) == "Parámetro de plugin");
    CHECK(mapActionLabel(MapAction::Bypass) == "Bypass de plugin");
    CHECK(mapActionLabel(MapAction::Mute) == "Mute de canal");
    CHECK(mapActionLabel(MapAction::Fader) == "Fader de canal");

    // Objetivos.
    const auto s = mappingState();
    CHECK(channelTargetText(s, ChannelId{2}) == "2 · Bajo");
    CHECK(channelTargetText(s, ChannelId{9}) == "Canal borrado");
    CHECK(pluginTargetText(s, PluginId{1}) == "1 · Voz › EQ voz");
    CHECK(pluginTargetText(s, PluginId{9}) == "Plugin borrado");
    CHECK(snapshotTargetText(s, SnapshotId{2}) == "2 · Cue 2");
    CHECK(snapshotTargetText(s, SnapshotId{9}) == "Cue borrado");
    CHECK(rangeText(0.1f, 0.9f, false) == "10 % a 90 %");
    CHECK(rangeText(0.9f, 0.1f, true) == "90 % a 10 %, invertido");

    // Filas.
    MappingBuildOptions named;
    named.paramName = [](const ParamAddress&) { return std::string("Gain|Mix"); };
    const auto rows = buildMappingRows(s, named);
    const auto* panic = rowById(rows, "bd6");
    REQUIRE(panic != nullptr);
    CHECK(panic->actionText == "Pánico");
    CHECK(panic->target == "Bypass global");
    const auto* pc = rowById(rows, "sn1:pc");
    REQUIRE(pc != nullptr);
    CHECK(pc->sourceText == "Program Change");
    CHECK(pc->actionText == "Recuperar cue");
    CHECK(pc->target == "1 · Intro");
    const auto* key = rowById(rows, "sn1:key");
    REQUIRE(key != nullptr);
    CHECK(key->sourceText == "Tecla");
    CHECK(key->detail == "F5");
    const auto* hole = rowById(rows, "sn2:pc");
    REQUIRE(hole != nullptr);
    CHECK(hole->detail == "Sin asignar");
    CHECK(hole->target == "2 · Cue 2");
    const auto* noKey = rowById(rows, "sn2:key");
    REQUIRE(noKey != nullptr);
    CHECK(noKey->detail == "Sin asignar");
    const auto* param = rowById(rows, "bd1");
    REQUIRE(param != nullptr);
    CHECK(param->sourceText == "CC");
    CHECK(param->actionText == "Parámetro de plugin");
    CHECK(param->target == "1 · Voz › EQ voz › Gain › Mix");
    CHECK(param->options == "10 % a 90 %");
    CHECK(rowById(rows, "bd2")->options == "Activa desde 64");
    CHECK(rowById(rows, "bd2")->target == "1 · Voz › EQ voz");
    CHECK(rowById(rows, "bd3")->options == "Alterna");
    CHECK(rowById(rows, "bd3")->target == "2 · Bajo");
    CHECK(rowById(rows, "bd4")->actionText == "Cue anterior");
    CHECK(rowById(rows, "bd4")->target == "Lista de cues");
    CHECK(rowById(rows, "bd5")->target == "Cue borrado");

    // El nombre del parámetro: sin nombre, «parámetro N»; el hueco del pánico y su objetivo.
    const auto unnamed = buildMappingRows(s);
    CHECK(rowById(unnamed, "bd1")->target == "1 · Voz › EQ voz › parámetro 5");
    auto noPanic = s;
    noPanic.control.bindings.pop_back();
    const auto withHole = buildMappingRows(noPanic);
    CHECK(rowById(withHole, "panic")->detail == "Sin asignar");
    CHECK(rowById(withHole, "panic")->target == "Bypass global");

    // OSC: con puerto y sin él.
    const auto* recall = rowById(rows, "osc:recall");
    REQUIRE(recall != nullptr);
    CHECK(recall->detail == "OSC UDP 9000 · /ws/snapshot/recall");
    CHECK(recall->target == "Cue N (el número va en el mensaje)");
    CHECK(rowById(rows, "osc:step")->actionText == "Cue siguiente o anterior");
    CHECK(rowById(rows, "osc:step")->target == "+1 siguiente, −1 anterior");
    CHECK(rowById(rows, "osc:param")->actionText == "Parámetro de plugin");
    CHECK(rowById(rows, "osc:param")->target == "Valor de 0 a 1");
    CHECK(rowById(buildMappingRows(mappingState(0)), "osc:recall")->detail == "OSC (cerrado) · /ws/snapshot/recall");
}

TEST_CASE("ws310 l es: recuento, vacio, cabecera y bloqueo del Mapping sin cambios respecto a antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    const auto make = [](int assigned, int holes)
    {
        std::vector<MappingRow> rows;
        for (int i = 0; i < assigned; ++i)
        {
            MappingRow r;
            r.assigned = true;
            rows.push_back(r);
        }
        for (int i = 0; i < holes; ++i)
            rows.push_back({});
        return rows;
    };
    CHECK(mappingCountText(make(0, 2), make(0, 2)) == "Sin asignaciones");
    CHECK(mappingCountText(make(1, 0), make(1, 0)) == "1 asignación");
    CHECK(mappingCountText(make(3, 0), make(3, 0)) == "3 asignaciones");
    CHECK(mappingCountText(make(0, 2), make(0, 0)) == "Sin asignaciones · se ven 0 de 2 filas");
    CHECK(mappingCountText(make(1, 1), make(1, 0)) == "1 asignación · se ven 1 de 2 filas");
    CHECK(mappingCountText(make(3, 1), make(2, 0)) == "3 asignaciones · se ven 2 de 4 filas");
    MappingFilter filter;
    CHECK(mappingEmptyText(filter) == "Aún no hay nada que asignar.");
    filter.text = "x";
    CHECK(mappingEmptyText(filter) == "Ninguna fila coincide con el filtro.");

    CHECK(describeMidiActivity({MidiSourceKind::ProgramChange, 1, 3, 0, 0}) == "PC 3 · canal 1");
    CHECK(describeMidiActivity({MidiSourceKind::ControlChange, 2, 7, 87, 0}) == "CC 7 · canal 2 · valor 87");
    CHECK(describeMidiActivity({MidiSourceKind::Note, 10, 40, 100, 0}) == "Nota 40 · canal 10 · velocidad 100");

    CHECK(mappingLockText(true, true) ==
          "Modo SHOW activo: la tabla es de sólo lectura. El pánico, el recall y las asignaciones que ya tienes siguen "
          "funcionando.");
    CHECK(mappingLockText(false, false) == "Sin conexión con el motor: las asignaciones no se pueden editar.");
    CHECK(mappingLockText(false, true).empty());

    // Cabecera: último mensaje, aprendizaje y estado del dispositivo.
    auto s = sampleState();
    const std::vector<MidiDeviceInfo> devices = {{"usb1", "Pedalera USB"}};
    auto header = describeMappingHeader(s, devices, true, false);
    CHECK(header.lastLine == "Aún no ha llegado ningún mensaje MIDI.");
    CHECK(header.learnLine.empty());
    CHECK(header.device == "Sin dispositivo MIDI. Elige uno de la lista para recibir Program Change.");
    s.control.lastMessage = MidiActivity{MidiSourceKind::ControlChange, 1, 7, 87, 0};
    s.control.learnArmed = true;
    s.control.midiDevice = "usb1";
    s.control.midiOpen = true;
    header = describeMappingHeader(s, devices, true, true);
    CHECK(header.lastLine == "Último mensaje: CC 7 · canal 1 · valor 87");
    CHECK(
        header.learnLine ==
        "Esperando MIDI… mueve el mando, toca la nota o envía el Program Change que quieres usar (30 s como máximo).");
    CHECK(header.device == "Conectado: Pedalera USB");
    CHECK(describeMappingHeader(s, devices, true, false).learnLine ==
          "Hay un aprendizaje MIDI en curso (30 s como máximo).");
    s.control.midiOpen = false;
    CHECK(describeMappingHeader(s, devices, true, false).device ==
          "No encontrado: Pedalera USB. Conéctalo y pulsa «Buscar dispositivos».");
    CHECK(describeMappingHeader(s, devices, false, false).device ==
          "Sin conexión con el motor: no se sabe el estado de la entrada MIDI.");
}

TEST_CASE("ws310 l es: panel Anadir asignacion sin cambios respecto a antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    const auto choices = addActionChoices();
    REQUIRE(choices.size() == 8);
    const char* hints[] = {"Un mando o fader MIDI mueve un parámetro de un plugin",
                           "Un botón o pedal activa y desactiva un plugin",
                           "Un botón o pedal silencia un canal",
                           "Un mensaje MIDI recupera un cue",
                           "Un pedal pasa al siguiente cue",
                           "Un pedal vuelve al cue anterior",
                           "Un pedal activa el pánico (bypass global)",
                           "Un fader MIDI mueve la ganancia de un canal"};
    for (std::size_t i = 0; i < 8; ++i)
    {
        INFO(i);
        CHECK(choices[i].hint == hints[i]);
        CHECK(choices[i].enabled == (i != 7));
        CHECK(choices[i].disabledReason == (i == 7 ? "En la 1.1" : ""));
    }

    const auto s = mappingState();
    MappingDraft d;
    d.action = MapAction::Fader;
    CHECK(draftProblem(d, s, false) == "El fader llega en la 1.1.");
    d.action = MapAction::RecallSnapshot;
    CHECK(draftProblem(d, s, false) == "Elige el cue.");
    d.action = MapAction::Param;
    CHECK(draftProblem(d, s, false) == "Elige el plugin.");
    d.plugin = PluginId{1};
    CHECK(draftProblem(d, s, false) == "Elige el parámetro.");
    d.param = ParamId{5};
    d.max = 2.0f;
    CHECK(draftProblem(d, s, false) == "El rango va de 0 a 100 %.");
    d.max = 1.0f;
    CHECK(draftProblem(d, s, false).empty());
    d.action = MapAction::Bypass;
    d.plugin = PluginId{9};
    CHECK(draftProblem(d, s, false) == "Elige el plugin.");
    d.action = MapAction::Mute;
    CHECK(draftProblem(d, s, false) == "Elige el canal.");
    d.channel = ChannelId{2};
    d.kind = MidiSourceKind::ProgramChange;
    d.action = MapAction::Param;
    d.plugin = PluginId{1};
    CHECK(draftProblem(d, s, true) == "Este mensaje MIDI no sirve para esa acción.");
    d.kind = MidiSourceKind::ControlChange;
    d.midiChannel = 20;
    CHECK(draftProblem(d, s, true) == "El canal MIDI va de 1 a 16 (o cualquiera).");
    d.midiChannel = 1;
    CHECK(draftProblem(d, s, true) == "Escribe el número de CC (0 a 127).");
    d.kind = MidiSourceKind::Note;
    CHECK(draftProblem(d, s, true) == "Escribe el número de nota (0 a 127).");
    d.action = MapAction::Mute;
    d.kind = MidiSourceKind::ProgramChange;
    CHECK(draftProblem(d, s, true) == "Escribe el número de programa (0 a 127).");
    d.number = 300;
    CHECK(draftProblem(d, s, true) == "El número va de 0 a 127.");

    // Etiqueta por defecto del binding nuevo (se guarda con él).
    d = {};
    d.action = MapAction::Mute;
    d.channel = ChannelId{2};
    d.kind = MidiSourceKind::Note;
    d.number = 36;
    d.midiChannel = 10;
    auto ops = opsToAdd(d, s);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].label == "Mute de canal · 2 · Bajo");
    d.action = MapAction::Panic;
    ops = opsToAdd(d, s);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].label == "Pánico · Bypass global");
    d.action = MapAction::NextSnapshot;
    ops = opsToLearnDraft(d, s);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].label == "Cue siguiente · Lista de cues");
    d.action = MapAction::RecallSnapshot;
    d.snapshot = SnapshotId{1};
    ops = opsToLearnDraft(d, s);
    REQUIRE(ops.size() == 1);
    CHECK(ops[0].label == "Recuperar cue · 1 · Intro");
    d.label = "Mi etiqueta";
    CHECK(opsToLearnDraft(d, s)[0].label == "Mi etiqueta");
    MappingRow row;
    row.actionText = "Pánico";
    CHECK(defaultBindingLabel(row) == "Pánico");
    row.target = "Bypass global";
    CHECK(defaultBindingLabel(row) == "Pánico · Bypass global");
}

TEST_CASE("ws310 l qps-ploc: los textos de Cues y Mapping salen entre marcas", "[ws310][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    checkPseudo(triggerText(std::nullopt));
    checkPseudo(triggerText(MidiProgramChange{1, 2}));
    checkPseudo(triggerShortText(MidiProgramChange{1, 2}));
    checkPseudo(cueLabel(1, "Intro"));
    checkPseudo(cueLabel(1, "Cue 1"));
    checkPseudo(snapshotCountText(sampleState()));
    checkPseudo(snapshotKeyText("", false));
    checkPseudo(assessSnapshotKey(sampleState(), SnapshotId{2}, KeyChord{}).reason);
    checkPseudo(changesText(1));
    checkPseudo(changesText(3));
    checkPseudo(recallButtonText(0));
    checkPseudo(recallButtonText(2));
    for (const auto src :
         {MapSource::ProgramChange, MapSource::ControlChange, MapSource::Note, MapSource::Key, MapSource::Remote})
        checkPseudo(mapSourceLabel(src));
    checkPseudo(mapSourceChip(MapSource::ProgramChange));
    for (const auto a : {MapAction::RecallSnapshot, MapAction::NextSnapshot, MapAction::PreviousSnapshot,
                         MapAction::Panic, MapAction::Param, MapAction::Bypass, MapAction::Mute, MapAction::Fader})
        checkPseudo(mapActionLabel(a));
    const auto s = mappingState();
    checkPseudo(channelTargetText(s, ChannelId{2}));
    checkPseudo(channelTargetText(s, ChannelId{9}));
    checkPseudo(pluginTargetText(s, PluginId{1}));
    checkPseudo(snapshotTargetText(s, SnapshotId{9}));
    checkPseudo(rangeText(0.1f, 0.9f, true));
    for (const auto& r : buildMappingRows(s))
    {
        INFO(r.id);
        checkPseudo(r.sourceText);
        checkPseudo(r.actionText);
        if (r.id.rfind("osc:", 0) == 0 || r.id.rfind("sn", 0) == 0 || r.id == "panic")
            checkPseudo(r.target);
        if (!r.assigned)
            checkPseudo(r.detail);
    }
    MappingFilter f;
    checkPseudo(mappingEmptyText(f));
    checkPseudo(mappingLockText(true, true));
    std::vector<MappingRow> none(1);
    checkPseudo(mappingCountText(none, none));
    checkPseudo(describeMidiActivity({MidiSourceKind::ControlChange, 1, 7, 87, 0}));
    checkPseudo(describeMappingHeader(s, {}, true, true).lastLine);
    checkPseudo(describeMappingHeader(s, {}, true, true).device);
    for (const auto& c : addActionChoices())
        checkPseudo(c.hint);
    MappingDraft d;
    d.action = MapAction::Fader;
    checkPseudo(draftProblem(d, s, false));
    // Los números sobreviven: el marcador se sustituye también en el pseudoidioma.
    CHECK(changesText(3).find('3') != std::string::npos);
}

TEST_CASE("ws310 l en: no queda espanol en un texto de muestra por plantilla", "[ws310][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    // WS-308: UNA comprobación de inglés exacto por caso (el plural, que es lo que la biblioteca decide); el resto lee
    // el valor del catálogo. El architect revisa el resto del inglés (tarea q).
    CHECK(changesText(2) == "2 changes");
    CHECK(changesText(1) == i18n::tr("app.cues.changes", {{"count", 1}}));
    CHECK(triggerText(std::nullopt) == i18n::tr("app.cues.trigger.none"));
    CHECK(mapActionLabel(MapAction::RecallSnapshot) == i18n::tr("app.mapping.action.recall"));
    // Las demás: el texto existe y es distinto del español.
    i18n::resetForTests();
    const auto es =
        std::vector<std::string>{triggerText(MidiProgramChange{1, 2}), recallButtonText(3),
                                 mapSourceLabel(MapSource::Note), mappingEmptyText({}), mappingLockText(false, false)};
    REQUIRE(i18n::setLanguage("en"));
    const auto en =
        std::vector<std::string>{triggerText(MidiProgramChange{1, 2}), recallButtonText(3),
                                 mapSourceLabel(MapSource::Note), mappingEmptyText({}), mappingLockText(false, false)};
    for (std::size_t i = 0; i < es.size(); ++i)
    {
        INFO(i << ": " << es[i] << " / " << en[i]);
        CHECK(es[i] != en[i]);
    }
}

// Textos que sólo se pintan o sólo salen en un estado raro de la vista: el español de cada plantilla, carácter a
// carácter, como estaba escrito en el código antes de pasar al catálogo (`git show HEAD:<archivo>`).
TEST_CASE("ws310 l es: plantillas pintadas o de estados raros dicen lo mismo que antes", "[ws310][i18n]")
{
    const LanguageGuard guard;
    using std::string_view;
    // Cues
    CHECK(i18n::tr("app.cues.delete") == "Borrar (mantén 1 s)");
    CHECK(i18n::tr("app.cues.delete.a11y") == "Borrar cue");
    CHECK(i18n::tr("app.cues.delete.hint") == "Mantén pulsado 1 s para borrar el cue");
    CHECK(i18n::tr("app.cues.diff.missingHead") == "Faltan en la sesión");
    CHECK(i18n::tr("app.cues.diff.moreLines", {{"count", 4}}) == "… y 4 líneas más");
    CHECK(i18n::tr("app.cues.list.more", {{"count", 4}}) == "… y 4 más");
    CHECK(i18n::tr("app.cues.diff.noChanges") == "Sin cambios: el estado actual ya coincide con este cue");
    CHECK(i18n::tr("app.cues.diff.headingActive", {{"count", 3}}) == "Cambios desde el recall (3)");
    CHECK(i18n::tr("app.cues.diff.headingNext", {{"count", 3}}) == "Qué cambiará (3)");
    CHECK(i18n::tr("app.cues.empty") == "No hay cues. Pulsa «Guardar nuevo» para capturar el estado actual.");
    CHECK(i18n::tr("app.cues.key.noCaptureTouch") ==
          "La tecla se asigna con un teclado físico: en modo Táctil no hay captura.");
    CHECK(i18n::tr("app.cues.key.titleNoneTouch") ==
          "Tecla de disparo del cue: sin tecla. Asignarla requiere un teclado físico, no disponible en modo Táctil");
    CHECK(i18n::tr("app.cues.key.titleSetTouch", {{"key", string_view("F5")}}) ==
          "Tecla de disparo del cue: F5. Asignarla requiere un teclado físico, no disponible en modo Táctil");
    CHECK(i18n::tr("app.cues.list.channels", {{"count", 5}}) == "Canales (5)");
    CHECK(i18n::tr("app.cues.list.plugins", {{"count", 7}}) == "Plugins (7)");
    CHECK(i18n::tr("app.cues.recall.help") ==
          "Aplica el cue. Pro: el recall safe (proteger canales o plugins del recall) no existe en Free.");
    CHECK(i18n::tr("app.cues.row.active") == "● ACTIVO");
    CHECK(i18n::tr("app.cues.row.activeThenTrigger") == "● ACTIVO  ·  ");
    CHECK(i18n::tr("app.cues.status.noSelection") == "No hay ningún cue seleccionado");
    CHECK(i18n::tr("app.cues.stepper.minus", {{"caption", string_view("Programa")}, {"step", 10}}) ==
          "Programa: menos 10");
    CHECK(i18n::tr("app.cues.stepper.plus", {{"caption", string_view("Programa")}, {"step", 10}}) ==
          "Programa: mas 10"); // sin tilde, como estaba
    CHECK(i18n::tr("app.cues.stepper.value", {{"caption", string_view("Canal")}, {"value", 3}}) == "Canal 3");
    CHECK(i18n::tr("app.cues.triggers") == "Disparadores");
    CHECK(i18n::tr("app.cues.triggers.show") == "Disparadores · mostrar");
    CHECK(i18n::tr("app.cues.triggers.hide") == "Disparadores · ocultar");
    CHECK(i18n::tr("app.cues.trigger.duplicate", {{"channel", 1},
                                                  {"program", 2},
                                                  {"number", 3},
                                                  {"info", string_view("Program Change: canal 1, programa 0")}}) ==
          "Aviso: canal 1, programa 2 ya es del cue 3. Program Change: canal 1, programa 0");
    CHECK(i18n::tr("app.cues.status.pcAssignedAlso", {{"number", 2}}) ==
          "Program Change asignado (también lo usa el cue 2)");
    // Mapping
    CHECK(i18n::tr("app.mapping.add.crumb.cue", {{"action", string_view("Recuperar cue")},
                                                 {"cue", string_view("1 · A")}}) == "Recuperar cue › 1 · A");
    CHECK(i18n::tr("app.mapping.add.crumb.target",
                   {{"action", string_view("Mute de canal")}, {"target", string_view("2 · Bajo")}}) ==
          "Mute de canal › 2 · Bajo");
    CHECK(i18n::tr("app.mapping.add.crumb.targetParam", {{"action", string_view("Parámetro de plugin")},
                                                         {"target", string_view("1 · Voz › EQ")},
                                                         {"param", string_view("Gain")}}) ==
          "Parámetro de plugin › 1 · Voz › EQ › Gain");
    CHECK(i18n::tr("app.mapping.add.crumb.param", {{"action", string_view("Parámetro de plugin")},
                                                   {"param", string_view("Gain")}}) == "Parámetro de plugin › Gain");
    CHECK(i18n::tr("app.mapping.add.empty.cues") == "No hay cues");
    CHECK(i18n::tr("app.mapping.add.empty.plugins") == "Este canal no tiene plugins");
    CHECK(i18n::tr("app.mapping.add.empty.noParams") == "Este plugin no publica parámetros todavía");
    CHECK(i18n::tr("app.mapping.add.empty.noMatch") == "Ningún parámetro coincide con la búsqueda");
    CHECK(i18n::tr("app.mapping.add.tooMany", {{"count", 412}}) == "Hay 412 parámetros: afine la búsqueda");
    CHECK(i18n::tr("app.mapping.add.entry.channel", {{"number", 2}, {"name", string_view("Bajo")}}) == "2 · Bajo");
    CHECK(i18n::tr("app.mapping.add.entry.channelNoPlugins", {{"number", 2}, {"name", string_view("Bajo")}}) ==
          "2 · Bajo  ·  sin plugins");
    CHECK(i18n::tr("app.mapping.add.entry.cue", {{"number", 2}, {"name", string_view("Intro")}}) == "2 · Intro");
    CHECK(i18n::tr("app.mapping.add.hint") == "Pulse Aprender y mueva el mando, o escriba el número y pulse Añadir.");
    CHECK(i18n::tr("app.mapping.add.midiChannel") == "Canal MIDI (0 = cualquiera)");
    CHECK(i18n::tr("app.mapping.add.number") == "Número");
    CHECK(i18n::tr("app.mapping.add.number.title") == "Número del mensaje, de 0 a 127");
    CHECK(i18n::tr("app.mapping.add.search") == "Buscar parámetro");
    CHECK(i18n::tr("app.mapping.add.title") == "Añadir una asignación de mando: parámetro, bypass, mute, cue o pánico");
    CHECK(i18n::tr("app.mapping.add.kind.pc.title") == "Mensaje Program Change");
    CHECK(i18n::tr("app.mapping.cancelLearn") == "Cancelar aprendizaje");
    CHECK(i18n::tr("app.mapping.channel.probe") == "Canal: 0 Nombre de canal largo");
    CHECK(i18n::tr("app.mapping.channel.probeAll") == "Canal: Todos los canales");
    CHECK(i18n::tr("app.mapping.channel.probeOne", {{"number", 3}, {"name", string_view("Bajo DI")}}) ==
          "Canal: 3 · Bajo DI");
    CHECK(i18n::tr("app.mapping.channel.all") == "Todos los canales");
    CHECK(i18n::tr("app.mapping.channel.select", {{"number", 3}, {"name", string_view("Bajo DI")}}) ==
          "Canal: 3 Bajo DI");
    CHECK(i18n::tr("app.mapping.channel.selectAll") == "Canal: Todos");
    CHECK(i18n::tr("app.mapping.source.selectAll") == "Fuente: Todas");
    CHECK(i18n::tr("app.mapping.source.select", {{"source", string_view("Nota")}}) == "Fuente: Nota");
    CHECK(i18n::tr("app.mapping.filter.bySource", {{"source", string_view("Nota")}}) == "Filtrar por Nota");
    CHECK(i18n::tr("app.mapping.column.source") == "Fuente");
    CHECK(i18n::tr("app.mapping.column.detail") == "Detalle");
    CHECK(i18n::tr("app.mapping.column.action") == "Acción");
    CHECK(i18n::tr("app.mapping.column.target") == "Objetivo");
    CHECK(i18n::tr("app.mapping.column.options") == "Opciones");
    CHECK(i18n::tr("app.mapping.column.value") == "Valor");
    CHECK(i18n::tr("app.mapping.header.lastError", {{"error", string_view("fallo")}}) == "Último error: fallo");
    CHECK(i18n::tr("app.mapping.learning") == "Esperando MIDI…");
    CHECK(i18n::tr("app.mapping.row.readOnly") == "Sólo lectura");
    CHECK(i18n::tr("app.mapping.row.what", {{"action", string_view("Pánico")},
                                            {"target", string_view("Bypass global")}}) == "Pánico · Bypass global");
    CHECK(i18n::tr("app.mapping.row.title", {{"source", string_view("CC")},
                                             {"detail", string_view("CC 7 · canal 1")},
                                             {"what", string_view("Pánico")}}) == "CC, CC 7 · canal 1, Pánico");
    CHECK(i18n::tr("app.mapping.row.labelled", {{"label", string_view("Aprender")}, {"what", string_view("Pánico")}}) ==
          "Aprender: Pánico");
    CHECK(i18n::tr("app.mapping.row.remove.title", {{"what", string_view("Pánico")}}) == "Quitar: Pánico");
    CHECK(i18n::tr("app.mapping.row.range.title", {{"what", string_view("Pánico")}}) == "Rango: Pánico");
    CHECK(i18n::tr("app.mapping.status.added") == "Asignación añadida");
    CHECK(i18n::tr("app.mapping.status.removed") == "Asignación quitada");
    CHECK(i18n::tr("app.mapping.status.rangeChanged") == "Rango cambiado");
    CHECK(i18n::tr("app.mapping.range.heading", {{"target", string_view("1 · Voz › EQ › Gain")}}) ==
          "Rango · 1 · Voz › EQ › Gain");
    CHECK(i18n::tr("app.mapping.range.from") == "De (%)");
    CHECK(i18n::tr("app.mapping.range.to") == "A (%)");
    CHECK(i18n::tr("app.mapping.range.inverted.title") == "Invertido: el mando al máximo da el valor «de»");
    CHECK(i18n::tr("app.mapping.title") == "Mapping");
}
