// WS-061: lógica pura de la pantalla Ajustes (filas de Program Change por snapshot, estado de la entrada MIDI,
// seguimiento del learn, política del modo SHOW, preferencias de apariencia) y el MIDI simulado del MockEngine. Sin
// ventanas ni dispositivos MIDI. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
SnapshotView snapshot(std::uint32_t id, const char* name, std::optional<MidiProgramChange> trigger = std::nullopt)
{
    SnapshotView s;
    s.id = SnapshotId{id};
    s.name = name;
    s.trigger = trigger;
    return s;
}

Binding recallBinding(std::uint32_t id, std::uint32_t snapshotId, int program, int channel = 1,
                      std::optional<int> bank = std::nullopt)
{
    Binding b;
    b.id = id;
    b.source = MidiSource{MidiSourceKind::ProgramChange, channel, program, bank};
    b.action.kind = ControlActionKind::RecallSnapshot;
    b.action.snapshot = SnapshotId{snapshotId};
    return b;
}

RackState sampleState()
{
    RackState st;
    st.snapshots = {snapshot(1, "Cancion 1", MidiProgramChange{1, 4}), snapshot(2, "Cancion 2"),
                    snapshot(3, "Cancion 3", MidiProgramChange{2, 9})};
    st.control.known = true;
    st.control.bindings = {recallBinding(1, 3, 12)};
    return st;
}

struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        path = std::filesystem::temp_directory_path() /
               ("ws061-" + std::to_string(std::random_device{}()) + "-" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}
} // namespace

TEST_CASE("ws061 rows: one row per snapshot with trigger, binding or unassigned", "[ws061][settings]")
{
    const auto rows = snapshotBindingRows(sampleState());
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].origin == SnapshotBindingRow::Origin::Trigger);
    CHECK(rows[0].text == "PC 4 · canal 1");
    CHECK(rows[1].origin == SnapshotBindingRow::Origin::None);
    CHECK(rows[1].text == "Sin asignar");
    CHECK_FALSE(rows[1].assigned());
    // Un binding recallSnapshot manda sobre el trigger del snapshot (el learn lo sustituye).
    CHECK(rows[2].origin == SnapshotBindingRow::Origin::Binding);
    CHECK(rows[2].text == "PC 12 · canal 1");
}

TEST_CASE("ws061 rows: learning marks only its row and only recall bindings of the snapshot count", "[ws061][settings]")
{
    auto st = sampleState();
    Binding other;
    other.id = 2;
    other.source = MidiSource{MidiSourceKind::ControlChange, 0, 7, std::nullopt};
    other.action.kind = ControlActionKind::SetMute;
    st.control.bindings.push_back(other);
    st.control.bindings.push_back(recallBinding(3, 3, 20, 1, 129));

    const auto rows = snapshotBindingRows(st, SnapshotId{2});
    CHECK_FALSE(rows[0].learning);
    CHECK(rows[1].learning);
    CHECK_FALSE(rows[2].learning);
    CHECK(snapshotBindingIds(st.control, SnapshotId{3}) == std::vector<std::uint32_t>{1, 3});
    CHECK(snapshotBindingIds(st.control, SnapshotId{1}).empty());
}

TEST_CASE("ws061 rows: midi source texts cover program, bank, note and omni", "[ws061][settings]")
{
    CHECK(describeMidiSource({MidiSourceKind::ProgramChange, 1, 5, std::nullopt}) == "PC 5 · canal 1");
    CHECK(describeMidiSource({MidiSourceKind::ProgramChange, 0, 5, 129}) == "PC 5 · cualquier canal · banco 129");
    CHECK(describeMidiSource({MidiSourceKind::Note, 10, 36, std::nullopt}) == "Nota 36 · canal 10");
    CHECK(describeMidiSource({MidiSourceKind::ControlChange, 0, 7, std::nullopt}) == "CC 7 · cualquier canal");
}

TEST_CASE("ws061 midi: the active device is marked by id or by name", "[ws061][settings]")
{
    auto st = sampleState();
    const std::vector<MidiDeviceInfo> devices{{"dev-1", "Controlador"}, {"dev-2", "Pedalera"}};
    st.control.midiDevice = "dev-2";
    st.control.midiOpen = true;
    auto view = describeMidi(st, devices, true, std::nullopt);
    REQUIRE(view.devices.size() == 2);
    CHECK_FALSE(view.devices[0].active);
    CHECK(view.devices[1].active);
    CHECK(view.status == "Conectado: Pedalera");

    st.control.midiDevice =
        "Controlador"; // el motor acepta el nombre y guarda el id, pero la sesión puede traer el nombre
    view = describeMidi(st, devices, true, std::nullopt);
    CHECK(view.devices[0].active);
    CHECK_FALSE(view.noDevices);
    CHECK(describeMidi(st, {}, true, std::nullopt).noDevices);
}

TEST_CASE("ws061 midi: the indicator reports open, not found, none and no link", "[ws061][settings]")
{
    auto st = sampleState();
    const std::vector<MidiDeviceInfo> devices{{"dev-1", "Controlador"}};
    auto view = describeMidi(st, devices, true, std::nullopt);
    CHECK(view.indicator == MidiIndicator::Idle);
    CHECK(view.status.find("Sin dispositivo") == 0);

    st.control.midiDevice = "dev-9";
    st.control.midiOpen = false;
    st.control.lastError = "No se encontró el dispositivo MIDI";
    view = describeMidi(st, devices, true, std::nullopt);
    CHECK(view.indicator == MidiIndicator::Warning);
    CHECK(view.status.find("No encontrado: dev-9") == 0);
    CHECK(view.error == "No se encontró el dispositivo MIDI");

    st.control.midiDevice = "dev-1";
    st.control.midiOpen = true;
    st.control.lastError.clear();
    view = describeMidi(st, devices, true, std::nullopt);
    CHECK(view.indicator == MidiIndicator::Ok);

    view = describeMidi(st, devices, false, std::nullopt);
    CHECK(view.indicator == MidiIndicator::Warning);
    CHECK(view.status.find("Sin conexi\xC3\xB3n") == 0);

    st.control.learnArmed = true;
    CHECK(describeMidi(st, devices, true, SnapshotId{2}).learnLine.find("Esperando MIDI") == 0);
    CHECK(describeMidi(st, devices, true, std::nullopt).learnLine.find("aprendizaje") != std::string::npos);
}

TEST_CASE("ws061 learn tracker: follows the engine arming and gives up when it never arms", "[ws061][settings]")
{
    LearnTracker t;
    CHECK_FALSE(t.target().has_value());
    t.start(SnapshotId{2}, 1000);
    CHECK(t.target() == SnapshotId{2});
    // Aún no se ve armado: se espera dentro del margen y no se suelta.
    CHECK_FALSE(t.update(false, 1100));
    CHECK(t.target().has_value());
    // Se arma y luego el motor lo desarma (llegó el PC, se canceló o caducó a los 30 s).
    CHECK_FALSE(t.update(true, 1200));
    CHECK(t.update(false, 1300));
    CHECK_FALSE(t.target().has_value());

    // Un learn que nunca llega a armarse (el comando falló) se suelta pasado el margen.
    t.start(SnapshotId{1}, 5000);
    CHECK_FALSE(t.update(false, 5000 + LearnTracker::kArmGraceMs - 1));
    CHECK(t.update(false, 5000 + LearnTracker::kArmGraceMs));
    CHECK_FALSE(t.target().has_value());

    t.start(SnapshotId{3}, 0);
    t.cancel();
    CHECK_FALSE(t.target().has_value());
    CHECK_FALSE(t.update(false, 10));
}

TEST_CASE("ws061 show: Settings is read only in SHOW and the policy locks its four commands", "[ws061][settings][show]")
{
    CHECK(settingsEditable(false));
    CHECK_FALSE(settingsEditable(true));
    CHECK(settingsLockText(false).empty());
    CHECK(settingsLockText(true).find("sólo lectura") != std::string::npos);

    const ShowModePolicy off{false};
    const ShowModePolicy on{true};
    for (const auto c : {RackCommand::SetMidiDevice, RackCommand::MidiLearn, RackCommand::RemoveBinding,
                         RackCommand::ChangeAppearance})
    {
        CHECK(off.isAllowed(c));
        CHECK_FALSE(on.isAllowed(c));
    }
}

TEST_CASE("ws061 prefs: ui-prefs.json round trips atomically and ignores damaged or unknown values",
          "[ws061][settings][prefs]")
{
    TempDir dir;
    UiPrefs prefs(dir.path);
    CHECK(prefs.persistent());
    CHECK_FALSE(prefs.load()); // no existe todavía
    CHECK_FALSE(prefs.density.has_value());

    prefs.density = Density::Touch;
    prefs.theme = ThemeMode::Light;
    REQUIRE(prefs.save());
    CHECK(std::filesystem::exists(dir.path / UiPrefs::kFileName));
    CHECK_FALSE(
        std::filesystem::exists(dir.path / (std::string(UiPrefs::kFileName) + ".tmp"))); // el temporal se renombró

    UiPrefs again(dir.path);
    REQUIRE(again.load());
    CHECK(again.density == Density::Touch);
    CHECK(again.theme == ThemeMode::Light);

    // Valores desconocidos: se ignoran uno a uno, el resto se conserva.
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::trunc);
        out << R"({"density": "gigante", "theme": "light"})";
    }
    UiPrefs odd(dir.path);
    REQUIRE(odd.load());
    CHECK_FALSE(odd.density.has_value());
    CHECK(odd.theme == ThemeMode::Light);

    // Archivo dañado: no se rompe nada y quedan sin fijar.
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::trunc);
        out << "{no es json";
    }
    UiPrefs broken(dir.path);
    CHECK_FALSE(broken.load());
    CHECK_FALSE(broken.density.has_value());
    CHECK_FALSE(broken.theme.has_value());

    // Sin carpeta viven en memoria y guardar no hace nada.
    UiPrefs memory;
    CHECK_FALSE(memory.persistent());
    CHECK(memory.save());
}

TEST_CASE("ws061 appearance: command line beats preferences beats defaults", "[ws061][settings][prefs]")
{
    UiPrefs prefs;
    CHECK(resolveAppearance({}, prefs) == Appearance{Density::Normal, ThemeMode::Dark});

    prefs.density = Density::Touch;
    prefs.theme = ThemeMode::Light;
    CHECK(resolveAppearance({}, prefs) == Appearance{Density::Touch, ThemeMode::Light});

    AppearanceRequest cli;
    cli.density = Density::Compact;
    CHECK(resolveAppearance(cli, prefs) == Appearance{Density::Compact, ThemeMode::Light});
    cli.theme = ThemeMode::Dark;
    CHECK(resolveAppearance(cli, prefs) == Appearance{Density::Compact, ThemeMode::Dark});

    CHECK(themeFromName("dark") == ThemeMode::Dark);
    CHECK(themeFromName("light") == ThemeMode::Light);
    CHECK_FALSE(themeFromName("sepia").has_value());
    CHECK(std::string(themeName(ThemeMode::Light)) == "light");
    CHECK(densityLabel(Density::Touch) == "Táctil");
    CHECK(themeLabel(ThemeMode::Dark) == "Clásico oscuro"); // WS-116 b: los dos de la v2 son los «clásicos»
}

TEST_CASE("ws061 data: version, session and section texts", "[ws061][settings]")
{
    DataInfo info;
    info.appVersion = "0.1.0";
    CHECK(describeVersions(info) == "Aplicación 0.1.0 · motor desconocida");
    info.engineVersion = "0.1.0";
    CHECK(describeVersions(info) == "Aplicación 0.1.0 · motor 0.1.0");
    CHECK(describeSessionPath(info) == "Sesión nueva, sin guardar");
    info.sessionPath = "C:/Users/tecnico/Documents/BacklineDSP/bar.wstage";
    CHECK(describeSessionPath(info) == info.sessionPath);
    CHECK(settingsSectionTitle(SettingsSection::Midi) == "MIDI");
    CHECK(settingsSectionTitle(SettingsSection::Data) == "Datos y sesión");
}

// ---- MIDI simulado del MockEngine -----------------------------------------------------------------------------------

TEST_CASE("ws061 mock: the learn receives a Program Change on the second update and replaces the old one",
          "[ws061][settings][mock]")
{
    auto mock = makeMock();
    const auto before = mock->state().snapshots;
    REQUIRE(before.size() >= 2);
    const auto id = before[0].id;
    mock->setSnapshotTrigger(id, MidiProgramChange{1, 0});

    int changes = 0;
    mock->setListener([&](const RackChange& c) { changes += c.control ? 1 : 0; });
    REQUIRE(mock->learnSnapshot(id) == CommandResult::Ok);
    CHECK(mock->state().control.learnArmed);
    CHECK(snapshotBindingRows(mock->state(), id)[0].learning);
    mock->update(0.1);
    CHECK(mock->state().control.learnArmed); // aún no ha llegado
    mock->update(0.2);
    CHECK_FALSE(mock->state().control.learnArmed);
    CHECK(changes >= 2);

    const auto rows = snapshotBindingRows(mock->state());
    CHECK(rows[0].origin == SnapshotBindingRow::Origin::Binding);
    CHECK(rows[0].text.find("PC ") == 0);
    CHECK_FALSE(mock->state().snapshots[0].trigger.has_value()); // el trigger viejo se quitó: un solo PC por snapshot
    REQUIRE(snapshotBindingIds(mock->state().control, id).size() == 1);
}

TEST_CASE("ws061 mock: remove clears bindings and trigger, cancel disarms, devices open the input",
          "[ws061][settings][mock]")
{
    auto mock = makeMock();
    const auto id = mock->state().snapshots[0].id;
    REQUIRE(mock->midiDevices().size() == 2);
    CHECK(mock->setMidiDevice("no-existe") == CommandResult::NotFound);
    REQUIRE(mock->setMidiDevice(mock->midiDevices()[0].id) == CommandResult::Ok);
    CHECK(mock->state().control.midiOpen);
    CHECK(mock->setMidiDevice(mock->midiDevices()[0].id) == CommandResult::NoChange);
    CHECK(mock->setMidiDevice("") == CommandResult::Ok);
    CHECK_FALSE(mock->state().control.midiOpen);

    REQUIRE(mock->learnSnapshot(id) == CommandResult::Ok);
    CHECK(mock->cancelLearn() == CommandResult::Ok);
    CHECK_FALSE(mock->state().control.learnArmed);
    CHECK(mock->cancelLearn() == CommandResult::NoChange);
    mock->update(0.1);
    mock->update(0.2);
    CHECK(snapshotBindingIds(mock->state().control, id).empty()); // cancelado: no llegó ningún binding

    REQUIRE(mock->learnSnapshot(id) == CommandResult::Ok);
    mock->update(0.3);
    mock->update(0.4);
    REQUIRE(snapshotBindingRows(mock->state())[0].assigned());
    REQUIRE(mock->removeSnapshotBinding(id) == CommandResult::Ok);
    CHECK_FALSE(snapshotBindingRows(mock->state())[0].assigned());
    CHECK(mock->removeSnapshotBinding(id) == CommandResult::NoChange);
    CHECK(mock->removeSnapshotBinding(SnapshotId{999}) == CommandResult::NotFound);
}

TEST_CASE("ws061 mock: SHOW locks the device, the learn and the removal but not the cancel",
          "[ws061][settings][mock][show]")
{
    auto mock = makeMock();
    const auto id = mock->state().snapshots[0].id;
    REQUIRE(mock->learnSnapshot(id) == CommandResult::Ok);
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    CHECK(mock->setMidiDevice(mock->midiDevices()[0].id) == CommandResult::Locked);
    CHECK(mock->learnSnapshot(id) == CommandResult::Locked);
    CHECK(mock->removeSnapshotBinding(id) == CommandResult::Locked);
    CHECK(mock->cancelLearn() == CommandResult::Ok); // soltar un learn armado antes de entrar en SHOW sigue permitido
    CHECK(mock->refreshMidiDevices() == CommandResult::Ok);
}
