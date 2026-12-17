// WS-312 (m): los textos de Ajustes, Canales › Dispositivo, el panel de cortes, el enlace de tablet y el informe de
// diagnóstico (lógica pura) salen del catálogo. Cada clave que usa el código del grupo existe en `es` y en `en`; el
// español sale carácter a carácter como antes en todas las variantes de cada plantilla; con `qps-ploc` los textos del
// grupo salen entre ⟦ ⟧; con `en` no queda español (una muestra por caso). Cada test fija el idioma él mismo y el
// guardián lo restaura a `es`. Nombres de TEST_CASE sólo ASCII.
#include "IoTestSupport.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/PairingLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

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
using namespace backlinedsp::ui::cuts;

namespace
{
// Archivos del grupo de WS-312 que quedan sin texto en español escrito (relativos a la raíz del repositorio). Quedan
// fuera, declarados: `DesignLogic.cpp` (nombres de familia de la galería de desarrollo), `FontRegistry.cpp` y
// `ExtensionRegistry.cpp` (registro de desarrollo, ADR-0019 §11) y los mensajes del enumerador que son del driver.
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/rack/SettingsLogic.cpp",
    "core/ui/src/rack/IoLogic.cpp",
    "core/ui/src/rack/CutsLogic.cpp",
    "core/ui/src/rack/PairingLogic.cpp",
    "core/ui/src/rack/DiagnosticsLogic.cpp",
    "core/ui/src/SettingsView.cpp",
    "core/ui/src/IoView.cpp",
    "core/ui/src/CortesPanel.cpp",
    "core/ui/src/PairingPanel.cpp",
    "core/ui/include/backlinedsp/ui/IoView.h",
    "core/ui/include/backlinedsp/ui/rack/PairingLogic.h",
    "core/ui/include/backlinedsp/ui/extension/UiExtension.h",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests(); // cada caso parte de `es` explícito
        i18n::setLanguage("es");
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

/// Un texto pseudotraducido: entre ⟦ ⟧.
void checkWrapped(const std::string& text)
{
    INFO(text);
    CHECK(text.rfind("\xE2\x9F\xA6", 0) == 0);
    CHECK(text.size() > 6);
    CHECK(text.compare(text.size() - 3, 3, "\xE2\x9F\xA7") == 0);
}

MidiSource source(MidiSourceKind kind, int channel, int number, std::optional<int> bank = std::nullopt)
{
    return MidiSource{kind, channel, number, bank};
}

CutEntry cut(CutKind kind, double valueMs, std::int64_t wallMs = 1'000'000)
{
    CutEntry e;
    e.seq = 1;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.valueMs = valueMs;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.wallTimeMs = wallMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

CutsSince since(SinceReason reason, const char* wallTime = "2026-11-12T21:04:00.000+01:00")
{
    CutsSince s;
    s.reason = reason;
    s.wallTime = wallTime;
    return s;
}
} // namespace

TEST_CASE("ws312 m claves: toda clave que usa el codigo del grupo existe en es y en en", "[ws312][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex literal(R"re("(app\.(?:settings|io|cuts|pairing|theme)\.[A-Za-z0-9_.]+)")re");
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
            // Una clave con plural (`app.cuts.panel.cuts`) existe como `_one` / `_other`.
            CHECK((i18n::has(key) || i18n::has(key + "_other")));
        }
    }
}

TEST_CASE("ws312 m lint: no queda texto en espanol escrito en el codigo del grupo", "[ws312][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    // Palabras españolas que no pueden aparecer dentro de un literal (los ids de ayuda y de fila son ASCII sin ellas).
    const std::vector<std::string> words = {"Cerrar",  "Quitar",      "Ajustes",     "Buscar",  "Cortes",    "Entrada",
                                            "Salida",  "Ninguno",     "Abrir",       "Copiar",  "Mostrar",   "Escane",
                                            "Renombr", "Nueva",       "Crear",       "Elige",   "Cargando",  "muestras",
                                            "hace ",   "Dispositivo", "Presupuesto", "Colecci", "Plantilla", "Informe"};
    for (const auto& file : kGroupFiles)
    {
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
            // Las claves, las rutas de `#include` y el único texto declarado que queda: el error que el enumerador real
            // pone cuando el motor no contesta (dato del motor, ADR-0019 §11: sale tal cual en `Error: …`).
            if (lit.rfind("app.", 0) == 0 || lit.rfind("backlinedsp/", 0) == 0 ||
                lit == "el dispositivo no respondi\\xC3\\xB3 a tiempo")
                continue;
            INFO(file << ": «" << lit << "»");
            // Ninguna letra con tilde ni «ñ» (en bruto o como secuencia \xC3..) en un literal.
            CHECK(lit.find("\\xc3") == std::string::npos);
            CHECK(lit.find("\\xC3") == std::string::npos);
            for (const auto& w : words)
                CHECK(lit.find(w) == std::string::npos);
            for (const unsigned char ch : lit)
                if (ch == 0xC3) // lead byte de las letras con tilde del español
                    CHECK(lit == "no es una letra con tilde");
        }
    }
}

TEST_CASE("ws312 m es: Ajustes (secciones, bloqueo, MIDI, apariencia, datos) sin cambios respecto a antes",
          "[ws312][i18n]")
{
    const LanguageGuard guard;
    CHECK(settingsSectionTitle(SettingsSection::Midi) == "MIDI");
    CHECK(settingsSectionTitle(SettingsSection::Tablet) == "Tablet");
    CHECK(settingsSectionTitle(SettingsSection::Appearance) == "Apariencia");
    CHECK(settingsSectionTitle(SettingsSection::Plugins) == "Plugins");
    CHECK(settingsSectionTitle(SettingsSection::Data) == "Datos y sesión");
    CHECK(settingsLockText(false).empty());
    CHECK(settingsLockText(true) ==
          "Modo SHOW activo: Ajustes está en sólo lectura. Desactiva el modo SHOW para cambiar algo.");

    // describeMidiSource: una clave por forma (tipo × canal o cualquiera × con o sin banco).
    CHECK(describeMidiSource(source(MidiSourceKind::ProgramChange, 1, 5)) == "PC 5 · canal 1");
    CHECK(describeMidiSource(source(MidiSourceKind::ProgramChange, 0, 5)) == "PC 5 · cualquier canal");
    CHECK(describeMidiSource(source(MidiSourceKind::ProgramChange, 1, 5, 129)) == "PC 5 · canal 1 · banco 129");
    CHECK(describeMidiSource(source(MidiSourceKind::ProgramChange, 0, 5, 129)) == "PC 5 · cualquier canal · banco 129");
    CHECK(describeMidiSource(source(MidiSourceKind::Note, 10, 36)) == "Nota 36 · canal 10");
    CHECK(describeMidiSource(source(MidiSourceKind::Note, 0, 36)) == "Nota 36 · cualquier canal");
    CHECK(describeMidiSource(source(MidiSourceKind::Note, 10, 36, 2)) == "Nota 36 · canal 10 · banco 2");
    CHECK(describeMidiSource(source(MidiSourceKind::Note, 0, 36, 2)) == "Nota 36 · cualquier canal · banco 2");
    CHECK(describeMidiSource(source(MidiSourceKind::ControlChange, 1, 7)) == "CC 7 · canal 1");
    CHECK(describeMidiSource(source(MidiSourceKind::ControlChange, 0, 7)) == "CC 7 · cualquier canal");
    CHECK(describeMidiSource(source(MidiSourceKind::ControlChange, 3, 7, 4)) == "CC 7 · canal 3 · banco 4");
    CHECK(describeMidiSource(source(MidiSourceKind::ControlChange, 0, 7, 4)) == "CC 7 · cualquier canal · banco 4");

    // Filas de cues: disparador, binding y sin asignar; líneas de aprendizaje.
    RackState st;
    SnapshotView a;
    a.id = SnapshotId{1};
    a.name = "Intro";
    a.trigger = MidiProgramChange{2, 12};
    SnapshotView b;
    b.id = SnapshotId{2};
    b.name = "Estribillo";
    SnapshotView c;
    c.id = SnapshotId{3};
    c.name = "Final";
    st.snapshots = {a, b, c};
    Binding bind;
    bind.id = 1;
    bind.source = source(MidiSourceKind::ProgramChange, 1, 5);
    bind.action.kind = ControlActionKind::RecallSnapshot;
    bind.action.snapshot = SnapshotId{2};
    st.control.bindings = {bind};
    const auto rows = snapshotBindingRows(st);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].text == "PC 12 · canal 2");
    CHECK(rows[1].text == "PC 5 · canal 1");
    CHECK(rows[2].text == "Sin asignar");
    st.control.learnArmed = true;
    CHECK(describeMidi(st, {}, true, SnapshotId{3}).learnLine ==
          "Esperando MIDI… envía el Program Change que quieres para este cue.");
    CHECK(describeMidi(st, {}, true, std::nullopt).learnLine == "Hay un aprendizaje MIDI en curso (30 s como máximo).");

    // Apariencia.
    CHECK(textScaleLabel(TextScale::Normal) == "Normal");
    CHECK(textScaleLabel(TextScale::Large) == "Grande");
    CHECK(textScaleLabel(TextScale::XLarge) == "Muy grande");
    CHECK(densityLabel(Density::Compact) == "Compacto");
    CHECK(densityLabel(Density::Normal) == "Normal");
    CHECK(densityLabel(Density::Touch) == "Táctil");
    CHECK(themeLabel(ThemeMode::Dark) == "Clásico oscuro");
    CHECK(themeLabel(ThemeMode::Light) == "Clásico claro");
    CHECK(themeLabel(ThemeMode::Estudio) == "Estudio");
    CHECK(themeLabel(ThemeMode::Escenario) == "Escenario");
    CHECK(themeLabel(ThemeMode::Consola) == "Consola");
    CHECK(themeSettingsLabel(ThemeMode::Consola) == "Consola (v2)");
    CHECK(themeSettingsLabel(ThemeMode::Dark) == "Clásico oscuro");
    // Los nombres del catálogo coinciden con los del generador de temas (themes.json).
    for (const auto mode : kAllThemes)
        CHECK(themeLabel(mode) == gen::kThemeLabels[themeIndex(mode)]);

    // Datos y sesión: las cuatro combinaciones de versión conocida o desconocida y la ruta de sesión nueva.
    DataInfo info;
    CHECK(describeVersions(info) == "Aplicación desconocida · motor desconocida");
    info.appVersion = "0.1.0";
    CHECK(describeVersions(info) == "Aplicación 0.1.0 · motor desconocida");
    info.engineVersion = "0.2.0";
    CHECK(describeVersions(info) == "Aplicación 0.1.0 · motor 0.2.0");
    info.appVersion.clear();
    CHECK(describeVersions(info) == "Aplicación desconocida · motor 0.2.0");
    CHECK(describeSessionPath(info) == "Sesión nueva, sin guardar");
    info.sessionPath = "C:/datos/sesion.backline";
    CHECK(describeSessionPath(info) == "C:/datos/sesion.backline");
}

TEST_CASE("ws312 m es: textos de Canales y Dispositivo (logica) sin cambios respecto a antes", "[ws312][i18n]")
{
    const LanguageGuard guard;
    IoState io;
    io.engine = EngineState::Running;
    io.lastError = "No device";
    CHECK(restoredDeviceNotice(io) == "No se pudo abrir el dispositivo elegido: No device.");
    io.deviceName = "Volt 276";
    CHECK(restoredDeviceNotice(io) == "No se pudo abrir el dispositivo elegido: No device. Se mantiene Volt 276.");
    CHECK(engineStateText(EngineState::Closed) == "Detenido");
    CHECK(engineStateText(EngineState::Starting) == "Abriendo...");
    CHECK(engineStateText(EngineState::Running) == "En marcha");
    CHECK(engineStateText(EngineState::DeviceLost) == "Dispositivo perdido");
    CHECK(engineStateText(EngineState::Error) == "Error");
    CHECK(bufferText(64, 0.0) == "64 muestras");
    CHECK(bufferText(64, 48000.0) == "64 muestras (1,3 ms)");
    CHECK(latencyMsText(0.0f) == "sin dato");
    CHECK(latencyMsText(5.3f) == "5,3 ms");

    LoopbackResult r;
    CHECK(loopbackText(r, 48000.0) == "Sin medir");
    r.phase = LoopbackPhase::Measuring;
    CHECK(loopbackText(r, 48000.0) == "Midiendo...");
    r.phase = LoopbackPhase::Done;
    r.latencyMs = 5.3f;
    r.latencySamples = 254;
    CHECK(loopbackText(r, 48000.0) == "5,3 ms (254 muestras)");
    r.phase = LoopbackPhase::NoSignal;
    CHECK(loopbackText(r, 48000.0) == "Sin señal: conecta una salida a una entrada");
    r.output = 2;
    r.input = 3;
    CHECK(loopbackText(r, 48000.0) == "Sin señal: conecta un cable de la salida 2 a la entrada 3");
    r.phase = LoopbackPhase::Done;
    r.detailed = true;
    r.reportedMs = 4.0f;
    r.hostAddedSamples = 62;
    const auto rowsB = loopbackBreakdown(r, 48000.0);
    REQUIRE(rowsB.size() == 3);
    CHECK(rowsB[0].first == "Total");
    CHECK(rowsB[0].second == "5,3 ms (254 muestras)");
    CHECK(rowsB[1].first == "Informada por el driver");
    CHECK(rowsB[1].second == "4,0 ms");
    CHECK(rowsB[2].first == "Añadida por el host");
    CHECK(rowsB[2].second == "1,3 ms (62 muestras)");
    CHECK(loopbackShowText() == "Bloqueada en modo SHOW: la prueba emite una señal por la salida");
    CHECK(showLockedText() == "Modo SHOW activo: dispositivo, tasa, buffer, patch y loopback están bloqueados");
    CHECK(deviceErrorText("").empty());
    CHECK(deviceErrorText("No device is connected to the PC.") == "desconectada");
    CHECK(deviceErrorText("El driver no se inicializa") == "con error");
    CHECK(deviceErrorIsDisconnected("No device is connected to the PC."));
    CHECK_FALSE(deviceErrorIsDisconnected("El driver no se inicializa"));
    AudioDeviceInfo device;
    device.inputNames = {"In 1", "In 2"};
    device.outputNames = {"Out 1", "Out 2"};
    CHECK(deviceSummaryText(device) == "2 ent / 2 sal");
    device.error = "No device is connected to the PC.";
    CHECK(deviceSummaryText(device) == "desconectada");

    // Informe de diagnóstico: etiquetas y avisos (el informe guardado no se traduce).
    CHECK(diagnosticsExportLabel() == "Exportar informe de diagnóstico");
    CHECK(diagnosticsSaveAsLabel() == "Guardar como…");
    CHECK(diagnosticsOpenFolderLabel() == "Abrir carpeta");
    CHECK(diagnosticsPrivacyNotice() ==
          "El informe incluye el nombre del equipo y rutas de archivos. Revísalo antes de compartirlo.");
    DiagnosticsState saved;
    saved.path = "C:/datos/informe.md";
    CHECK(describeDiagnosticsSaved(saved) == "Informe guardado en C:/datos/informe.md");
    DiagnosticsState failed;
    CHECK(describeDiagnosticsFailure(failed) == "No se pudo exportar el informe: error desconocido");
    failed.error = "disco lleno";
    CHECK(describeDiagnosticsFailure(failed) == "No se pudo exportar el informe: disco lleno");
}

TEST_CASE("ws312 m es: el enumerador de dispositivos compone sus avisos en el hilo de la interfaz", "[ws312][i18n]")
{
    const LanguageGuard guard;
    using namespace io_test;
    const auto setup = [](const std::string& in, const std::string& out)
    {
        AudioDeviceSetup s;
        s.backend = "ASIO";
        s.inputDevice = in;
        s.outputDevice = out;
        return s;
    };
    {
        // Un driver ASIO sin su interfaz: «Desconectada: …» (el texto del driver va tal cual).
        auto state = std::make_shared<FakeState>();
        auto scanner = makeScanner(state);
        scanner->describe(setup(kUnplugged, kUnplugged));
        REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Failed; }));
        CHECK(scanner->describeState().message == "Desconectada: No device is connected to the PC.");
    }
    {
        // Plazo vencido en milisegundos (la descripción se queda esperando en la puerta, que se abre al final).
        auto state = std::make_shared<FakeState>();
        state->describeGate = std::make_shared<Gate>();
        auto scanner = makeScanner(state);
        scanner->setProbeTimeoutMs(40);
        scanner->describe(setup(kVolt, kVolt));
        REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::TimedOut; }));
        CHECK(scanner->describeState().message == "El dispositivo no respondió en 40 ms");
        state->describeGate->release();
    }
    {
        // Un fallo al listar: «Error al enumerar: …».
        auto state = std::make_shared<FakeState>();
        state->throwOnList = true;
        auto scanner = makeScanner(state);
        REQUIRE(scanner->start());
        REQUIRE(waitFor([&] { return !scanner->scanning(); }));
        CHECK(scanner->catalog().error == "Error al enumerar: fallo simulado");
    }
    {
        // Un enumerador que falla al describir (con texto y sin él) y al listar sin texto.
        struct Throwing final : IDeviceLister
        {
            int mode = 0;
            std::vector<std::string> listBackends() override
            {
                return {"ASIO"};
            }
            AudioBackendDevices listDeviceNames(std::string_view) override
            {
                if (mode == 2)
                    throw 7;
                return {};
            }
            AudioDeviceDescription describe(const AudioDeviceSetup&) override
            {
                if (mode == 1)
                    throw std::runtime_error("boom");
                throw 7;
            }
        };
        for (const int mode : {0, 1})
        {
            auto scanner = std::make_shared<DeviceScanner>(
                [mode]() -> std::unique_ptr<IDeviceLister>
                {
                    auto l = std::make_unique<Throwing>();
                    l->mode = mode;
                    return l;
                });
            scanner->describe(setup("x", "x"));
            REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Failed; }));
            CHECK(scanner->describeState().message ==
                  (mode == 0 ? "Error: Error desconocido al describir" : "Error: boom"));
        }
        auto scanner = std::make_shared<DeviceScanner>(
            []() -> std::unique_ptr<IDeviceLister>
            {
                auto l = std::make_unique<Throwing>();
                l->mode = 2;
                return l;
            });
        REQUIRE(scanner->start());
        REQUIRE(waitFor([&] { return !scanner->scanning(); }));
        CHECK(scanner->catalog().error == "Error desconocido al enumerar");
    }
    {
        // Sin enumerador (la fábrica no da ninguno).
        auto scanner = std::make_shared<DeviceScanner>([]() -> std::unique_ptr<IDeviceLister> { return nullptr; });
        REQUIRE(scanner->start());
        REQUIRE(waitFor([&] { return !scanner->scanning(); }));
        CHECK(scanner->catalog().error == "No hay enumerador de dispositivos");
        scanner->describe(setup(kVolt, kVolt));
        REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Failed; }));
        CHECK(scanner->describeState().message == "Error: No hay enumerador de dispositivos");
    }
}

TEST_CASE("ws312 m es: tiempos, causas, ultimo corte y resumen del panel de cortes sin cambios respecto a antes",
          "[ws312][i18n]")
{
    const LanguageGuard guard;
    CHECK(agoText(5'000) == "hace 5 s");
    CHECK(agoText(120'000) == "hace 2 min");
    CHECK(agoText(7'300'000) == "hace 2 h");
    CHECK(durationText(45'000) == "45 s");
    CHECK(durationText(180'000) == "3 min");
    CHECK(durationText(220'000) == "3 min 40 s");
    CHECK(durationText(7'200'000) == "2 h");
    CHECK(durationText(7'500'000) == "2 h 5 min");

    CHECK(sinceText(since(SinceReason::User)) == "desde que lo pusiste a cero, a las 21:04");
    CHECK(sinceText(since(SinceReason::DeviceRestored)) == "desde que volvió la interfaz de audio, a las 21:04");
    CHECK(sinceText(since(SinceReason::Open)) == "desde que se abrió el audio, a las 21:04");
    CHECK(sinceText(since(SinceReason::User, "")) == "desde que lo pusiste a cero");
    CHECK(sinceText(since(SinceReason::DeviceRestored, "")) == "desde que volvió la interfaz de audio");
    CHECK(sinceText(since(SinceReason::Open, "")) == "desde que se abrió el audio");
    CHECK(emptyText(std::nullopt) == "Sin cortes de audio. Todo bien.");
    CHECK(emptyText(since(SinceReason::Open)) == "Sin cortes de audio desde las 21:04. Todo bien.");
    CHECK(resetDoneText("") == "Contador a cero");
    CHECK(resetDoneText("21:30") == "Contador a cero · 21:30");

    CHECK(causeName(Cause::Overload, false) == "Sobrecarga de CPU");
    CHECK(causeName(Cause::Late, true) == "El sistema llamó tarde al audio");
    CHECK(causeName(Cause::Late, false) == "Windows llamó tarde al audio");
    CHECK(causeName(Cause::Driver, false) == "La interfaz o su driver avisó de un corte");
    CHECK(causeSentence(Cause::Overload, false) ==
          "Los plugins y el motor no terminaron a tiempo. Suele ser la CPU al límite o un plugin pesado.");
    CHECK(causeSentence(Cause::Late, false) ==
          "El sistema tardó en atender a BacklineDSP. Suele ser otro programa, un driver o el ahorro de energía.");
    CHECK(causeSentence(Cause::Driver, false) ==
          "La interfaz de audio avisó de que perdió datos. Revisa el cable, el puerto USB y el driver.");
    CHECK(kindName(CutKind::Overload, false) == "Sobrecarga de CPU");
    CHECK(kindName(CutKind::Late, true) == "El sistema llamó tarde");
    CHECK(kindName(CutKind::Late, false) == "Windows llamó tarde");
    CHECK(kindName(CutKind::Driver, false) == "La interfaz avisó de un corte");
    CHECK(kindName(CutKind::Startup, false) == "Al arrancar el audio");
    CHECK(kindName(CutKind::Interruption, false) == "Parón del sistema");

    // «Último»: con o sin duración × cuenta o no cuenta.
    const std::int64_t now = 1'012'000;
    CHECK(lastText(cut(CutKind::Late, 23.0), now, false) == "Último: hace 12 s · Windows llamó tarde · 23 ms");
    CHECK(lastText(cut(CutKind::Late, 0.0), now, false) == "Último: hace 12 s · Windows llamó tarde");
    CHECK(lastText(cut(CutKind::Driver, 0.0), now, false) == "Último: hace 12 s · La interfaz avisó de un corte");
    CHECK(lastText(cut(CutKind::Startup, 60.0), now, false) ==
          "Último: hace 12 s · Al arrancar el audio · 60 ms (no cuenta)");
    CHECK(lastText(cut(CutKind::Interruption, 0.0), now, false) == "Último: hace 12 s · Parón del sistema (no cuenta)");

    // Detalle: muestras o ms, con o sin «llevaba».
    auto e = cut(CutKind::Late, 23.0);
    CHECK(lastDetailText(e, 48000.0) ==
          "Con un buffer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha.");
    CHECK(lastDetailText(e, 0.0) == "Con un buffer de 5,3 ms; llevaba 3 min 40 s con el audio en marcha.");
    e.msSinceStreamStart = -1.0;
    CHECK(lastDetailText(e, 48000.0) == "Con un buffer de 256 muestras (5,3 ms).");
    CHECK(lastDetailText(e, 0.0) == "Con un buffer de 5,3 ms.");
    e.periodMs = 0.0;
    CHECK(lastDetailText(e, 48000.0).empty());

    CHECK(backendKindName(BackendKind::WindowsShared) == "Windows Audio");
    CHECK(backendKindName(BackendKind::WindowsExclusive) == "Windows Audio (exclusivo)");
    CHECK(backendKindName(BackendKind::Asio) == "ASIO");
    CHECK(backendKindName(BackendKind::Unknown) == "Desconocido");

    // Texto que se copia: con causas y sin ellas.
    CutsSummary s;
    s.known = true;
    s.total = 3;
    s.overload = 1;
    s.late = 2;
    s.startup = 1;
    s.since = since(SinceReason::Open);
    s.last = cut(CutKind::Late, 23.0);
    CHECK(summaryText(s, "ASIO", now) == "Cortes de audio: 3 (desde que se abrió el audio, a las 21:04)\n"
                                         "- Sobrecarga de CPU: 1\n"
                                         "- Windows llamó tarde al audio: 2\n"
                                         "- La interfaz o su driver avisó de un corte: 0\n"
                                         "No cuentan: 1 al arrancar, 0 parones del sistema\n"
                                         "Último: hace 12 s · Windows llamó tarde · 23 ms\n"
                                         "Dispositivo: ASIO\n");
    CutsSummary legacy;
    legacy.total = 2;
    CHECK(summaryText(legacy, "", 0) == "Cortes de audio: 2\nEste motor no distingue la causa de los cortes.\n");
}

TEST_CASE("ws312 m es: el consejo de cada tipo de dispositivo y causa dice lo mismo que antes", "[ws312][i18n]")
{
    const LanguageGuard guard;
    const std::string B = "Sube el buffer un escalón en Canales › Dispositivo.";
    const std::string show = " Con SHOW activo no puedes cambiarlo; hazlo en el descanso.";
    const std::string closeOthers = "Cierra otros programas abiertos.";
    const std::string removeHeavy = "Quita o pon en bypass el plugin más pesado.";
    const std::string checkCablePort = "Revisa el cable y el puerto.";
    const std::string updateDriver = "Actualiza el driver.";
    const std::string toAsio = "Cambia a ASIO o a Windows Audio.";
    struct Case
    {
        BackendKind backend;
        Cause cause;
        std::vector<std::string> steps;
        bool device;
    };
    const std::vector<Case> cases = {
        {BackendKind::WindowsShared,
         Cause::Overload,
         {"Baja la carga: pon en bypass el plugin más pesado o quita uno (mira «CPU» en la barra).",
          "Cierra los programas que no uses. El buffer lo fija Windows: aquí no se puede cambiar."},
         false},
        {BackendKind::WindowsShared,
         Cause::Late,
         {closeOthers, "Pon el plan de energía en «Alto rendimiento» y enchufa el portátil.",
          "Para directo, cambia al driver de baja latencia de tu interfaz (ASIO)."},
         false},
        {BackendKind::WindowsShared,
         Cause::Driver,
         {"Revisa el cable y el puerto USB (prueba otro puerto directo, sin concentrador).",
          "Actualiza el driver de la interfaz.", "Si persiste, prueba el driver ASIO de la interfaz."},
         false},
        {BackendKind::WindowsExclusive, Cause::Overload, {B, removeHeavy}, true},
        {BackendKind::WindowsExclusive,
         Cause::Late,
         {closeOthers, "Pon el plan de energía en «Alto rendimiento» y desactiva el ahorro de USB.", B},
         true},
        {BackendKind::WindowsExclusive,
         Cause::Driver,
         {"Revisa el cable y el puerto USB, sin concentrador.", B, updateDriver},
         true},
        {BackendKind::Asio, Cause::Overload, {B, removeHeavy}, true},
        {BackendKind::Asio,
         Cause::Late,
         {B, "Pon el plan de energía en «Alto rendimiento» y cierra otros programas.", "Actualiza el driver ASIO."},
         true},
        {BackendKind::Asio,
         Cause::Driver,
         {"Sube el buffer en el panel de control del driver ASIO de la interfaz (a veces es distinto al de "
          "BacklineDSP).",
          checkCablePort, updateDriver},
         false},
        {BackendKind::DirectSound,
         Cause::Overload,
         {"Cambia a ASIO o a Windows Audio si tu interfaz lo ofrece (DirectSound añade mucha latencia y no es fiable "
          "en directo).",
          "Quita un plugin pesado."},
         true},
        {BackendKind::DirectSound,
         Cause::Late,
         {toAsio, "Cierra otros programas y pon el plan de energía en «Alto rendimiento»."},
         true},
        {BackendKind::DirectSound, Cause::Driver, {toAsio, checkCablePort}, true},
        {BackendKind::CoreAudio, Cause::Overload, {B, removeHeavy}, true},
        {BackendKind::CoreAudio, Cause::Late, {closeOthers, "Desactiva el «Modo de bajo consumo» de macOS.", B}, true},
        {BackendKind::CoreAudio, Cause::Driver, {checkCablePort, B, updateDriver}, true},
        {BackendKind::Unknown, Cause::Overload, {removeHeavy, "Revisa el dispositivo en Canales › Dispositivo."}, true},
        {BackendKind::Unknown, Cause::Late, {closeOthers, "Pon el plan de energía en «Alto rendimiento»."}, false},
        {BackendKind::Unknown, Cause::Driver, {checkCablePort, updateDriver}, false},
    };
    for (const auto& c : cases)
    {
        CutsSummary s;
        s.known = true;
        s.total = 10;
        (c.cause == Cause::Overload ? s.overload : c.cause == Cause::Late ? s.late : s.driver) = 10;
        for (const bool showMode : {false, true})
        {
            AdviceContext ctx;
            ctx.showMode = showMode;
            const auto advice = adviceFor(s, c.backend, ctx);
            INFO(static_cast<int>(c.backend) << " / " << static_cast<int>(c.cause) << " / SHOW " << showMode);
            REQUIRE(advice.mode == Advice::Mode::Causes);
            REQUIRE(advice.items.size() == 1);
            CHECK(advice.pointsToDevice == c.device);
            std::vector<std::string> got{advice.items[0].main};
            got.insert(got.end(), advice.items[0].then.begin(), advice.items[0].then.end());
            REQUIRE(got.size() == c.steps.size());
            for (std::size_t i = 0; i < got.size(); ++i)
            {
                const bool changes = c.steps[i] == B || c.steps[i].rfind("Cambia a ASIO", 0) == 0 ||
                                     c.steps[i].rfind("Revisa el dispositivo", 0) == 0;
                CHECK(got[i] == c.steps[i] + (showMode && changes ? show : std::string()));
            }
        }
    }
    CutsSummary none;
    none.known = true;
    CHECK(adviceFor(none, BackendKind::Asio, {}).text == "No hace falta tocar nada.");
    CutsSummary few;
    few.known = true;
    few.total = 2;
    few.late = 2;
    CHECK(adviceFor(few, BackendKind::Asio, {}).text ==
          "Con tan pocos cortes puede ser casual. Pon a cero y sigue observando antes de cambiar nada.");
    AdviceContext sizes;
    sizes.bufferSize = 128;
    sizes.bufferSizes = {128, 256};
    sizes.sampleRate = 48000.0;
    CHECK(
        bufferStepText(sizes) ==
        "Sube el buffer un escalón en Canales › Dispositivo (de 128 a 256 muestras; de 2,7 ms a 5,3 ms de latencia).");
    CHECK(bufferStepText({}) == B);
}

TEST_CASE("ws312 m es: el historial de cortes dice lo mismo que antes en cada forma", "[ws312][i18n]")
{
    const LanguageGuard guard;
    std::vector<CutEntry> entries;
    std::uint64_t seq = 0;
    const auto add = [&](CutEntry e)
    {
        e.seq = ++seq;
        entries.push_back(std::move(e));
    };
    auto overload = cut(CutKind::Overload, 31.0);
    overload.driverXruns = 2;
    add(overload);                 // 1
    add(cut(CutKind::Late, 40.0)); // 2
    auto drv = cut(CutKind::Driver, 0.0);
    drv.driverXruns = 3;
    add(drv); // 3
    auto drv1 = cut(CutKind::Driver, 0.0);
    drv1.driverXruns = 1;
    add(drv1);                            // 4
    add(cut(CutKind::Startup, 60.0));     // 5
    add(cut(CutKind::Interruption, 0.0)); // 6
    CutEntry mark;
    mark.type = CutEntryType::Reset;
    add(mark); // 7
    mark.type = CutEntryType::DeviceOpened;
    mark.device = "Focusrite USB ASIO";
    mark.sampleRate = 48000.0;
    mark.bufferSize = 128;
    add(mark); // 8
    mark.bufferSize = 0;
    add(mark); // 9
    mark.sampleRate = 0.0;
    mark.bufferSize = 128;
    add(mark); // 10
    mark.bufferSize = 0;
    add(mark); // 11
    mark.type = CutEntryType::DeviceLost;
    mark.reason = "unplugged";
    add(mark); // 12
    mark.reason.clear();
    add(mark); // 13
    mark.type = CutEntryType::DeviceRestored;
    add(mark); // 14
    const auto rows = historyRows(entries, HistoryFilter::All, false, 48000.0);
    REQUIRE(rows.size() == 14);
    const auto text = [&](std::uint64_t id)
    {
        for (const auto& r : rows)
            if (r.seq == id)
                return r.text;
        return std::string("<falta>");
    };
    CHECK(text(1) == "Sobrecarga de CPU · 31 ms");
    CHECK(text(2) == "Windows llamó tarde · 40 ms");
    CHECK(text(3) == "La interfaz avisó de un corte · 3 avisos");
    CHECK(text(4) == "La interfaz avisó de un corte");
    CHECK(text(5) == "Al arrancar el audio · 60 ms (no cuenta)");
    CHECK(text(6) == "Parón del sistema (no cuenta)");
    CHECK(text(7) == "Contador puesto a cero");
    CHECK(text(8) == "Se abrió «Focusrite USB ASIO» · 48 kHz · buffer 128");
    CHECK(text(9) == "Se abrió «Focusrite USB ASIO» · 48 kHz");
    CHECK(text(10) == "Se abrió «Focusrite USB ASIO» · buffer 128");
    CHECK(text(11) == "Se abrió «Focusrite USB ASIO»");
    CHECK(text(12) == "Se perdió «Focusrite USB ASIO» (unplugged)");
    CHECK(text(13) == "Se perdió «Focusrite USB ASIO»");
    CHECK(text(14) == "Volvió «Focusrite USB ASIO»; contador a cero");
    for (const auto& r : rows)
        if (r.seq == 1)
            CHECK(r.detail ==
                  "Con un buffer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha. La interfaz "
                  "también avisó (2).");
    CutsLog log;
    failLog(log, "");
    CHECK(log.error == "No se pudo leer el historial.");
    failLog(log, "sin respuesta");
    CHECK(log.error == "sin respuesta");
}

TEST_CASE("ws312 m es: el emparejamiento de tablets dice lo mismo que antes en cada fase", "[ws312][i18n]")
{
    const LanguageGuard guard;
    PairingInputs in;
    in.remotesUsed = 0;
    in.remotesMax = 1;
    in.linked = false;
    auto v = describePairing(in);
    CHECK(v.title == "Tablets y remoto web");
    CHECK(v.toggleLabel == "Permitir tablets en la red local");
    CHECK(
        v.note ==
        "El token cambia cada vez que se abre BacklineDSP: una tablet emparejada antes tendrá que volver a escanear.");
    CHECK(v.remotesText == "Remotos conectados: 0 de 1");
    CHECK(v.status == "Sin conexión con el motor.");
    CHECK(v.detail == "Cuando vuelva la conexión podrás abrir o cerrar la red local desde aquí.");
    in.remotesMax = -1;
    in.remotesUsed = 2;
    in.linked = true;
    v = describePairing(in);
    CHECK(v.remotesText == "Remotos conectados: 2");
    CHECK(v.status == "La red local está cerrada: el motor sólo atiende a este equipo.");
    CHECK(v.detail ==
          "Al activarla, el motor cierra y vuelve a abrir su puerto: esta ventana y cualquier tablet conectada se "
          "cortan un instante y reconectan solas. El audio no se interrumpe. La primera vez, Windows puede preguntar "
          "si permites el acceso en tu red.");
    in.lan = true;
    v = describePairing(in);
    CHECK(v.warning ==
          "El código QR lleva la llave de acceso: quien lo escanee puede controlar BacklineDSP. Muéstralo sólo a quien "
          "debe verlo y cierra la red local al terminar.");
    CHECK(v.status == "La red local está abierta, pero este equipo no tiene ninguna dirección de red.");
    CHECK(v.detail == "Conéctalo a la misma Wi-Fi o red que la tablet y vuelve a abrir este panel.");
    in.addresses = {"192.168.1.20"};
    v = describePairing(in);
    CHECK(v.status == "La red local está abierta, pero el motor aún no ha publicado su puerto.");
    CHECK(v.detail == "Espera un momento y vuelve a abrir este panel.");
    in.port = 9470;
    v = describePairing(in);
    CHECK(v.status == "Abre esta dirección en la tablet (misma red):");
    CHECK(v.detail ==
          "No se pudo leer la llave de acceso, así que no hay código QR. Escribe el token en la tablet: lo tienes en "
          "engine.json, en la carpeta de datos de BacklineDSP.");
    in.token = "abc";
    v = describePairing(in);
    CHECK(v.status == "Escanea el código con la cámara de la tablet, o abre esta dirección y escribe el token:");
    CHECK(v.detail == "La tablet debe estar en la misma red que este equipo.");
    CHECK(v.tokenButtonLabel == "Mostrar token");
    in.revealToken = true;
    in.addresses = {"192.168.1.20", "10.0.0.5"};
    v = describePairing(in);
    CHECK(v.detail == "Este equipo tiene varias direcciones: si la tablet no conecta, prueba con otra.");
    CHECK(v.tokenButtonLabel == "Ocultar token");
}

TEST_CASE("ws312 m qps-ploc: los textos del grupo salen entre corchetes de pseudotraduccion", "[ws312][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    checkWrapped(settingsSectionTitle(SettingsSection::Appearance));
    checkWrapped(settingsLockText(true));
    checkWrapped(describeMidiSource(source(MidiSourceKind::ProgramChange, 1, 5)));
    checkWrapped(describeMidiSource(source(MidiSourceKind::ControlChange, 0, 7, 4)));
    checkWrapped(densityLabel(Density::Touch));
    checkWrapped(textScaleLabel(TextScale::XLarge));
    checkWrapped(themeLabel(ThemeMode::Escenario));
    checkWrapped(themeSettingsLabel(ThemeMode::Consola));
    DataInfo info;
    checkWrapped(describeVersions(info));
    checkWrapped(describeSessionPath(info));

    checkWrapped(engineStateText(EngineState::Running));
    checkWrapped(bufferText(64, 48000.0));
    checkWrapped(loopbackShowText());
    checkWrapped(showLockedText());
    checkWrapped(deviceErrorText("x"));
    checkWrapped(diagnosticsPrivacyNotice());
    checkWrapped(diagnosticsSaveAsLabel());

    checkWrapped(agoText(5'000));
    checkWrapped(durationText(220'000));
    checkWrapped(causeName(Cause::Late, true));
    checkWrapped(causeSentence(Cause::Driver, false));
    checkWrapped(kindName(CutKind::Interruption, false));
    checkWrapped(lastText(cut(CutKind::Late, 23.0), 1'012'000, false));
    checkWrapped(sinceText(since(SinceReason::User)));
    checkWrapped(emptyText(std::nullopt));
    checkWrapped(bufferStepText({}));
    CutsSummary s;
    s.known = true;
    s.total = 10;
    s.late = 10;
    const auto advice = adviceFor(s, BackendKind::DirectSound, {});
    checkWrapped(advice.items[0].main);
    for (const auto& step : advice.items[0].then)
        checkWrapped(step);
    for (const auto& row : historyRows({cut(CutKind::Late, 40.0)}, HistoryFilter::All, false, 48000.0))
    {
        checkWrapped(row.text);
        checkWrapped(row.detail);
    }

    PairingInputs in;
    in.linked = true;
    in.lan = true;
    in.port = 9470;
    in.addresses = {"192.168.1.20"};
    in.token = "abc";
    const auto v = describePairing(in);
    checkWrapped(v.status);
    checkWrapped(v.detail);
    checkWrapped(v.warning);
    checkWrapped(v.note);
    checkWrapped(v.remotesText);
    checkWrapped(v.tokenButtonLabel);
}

TEST_CASE("ws312 m en: Ajustes, Dispositivo, cortes y tablet salen en ingles (una muestra por caso)", "[ws312][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    // Los dos rótulos que otras frases citan (fijados por el encargo): «Táctil» → «Touch» y «Buscar dispositivos» →
    // «Scan for devices». El resto del inglés lo revisa el architect: aquí sólo se comprueba que ya no sale el español.
    CHECK(densityLabel(Density::Touch) == i18n::tr("app.settings.density.touch")); // el valor lo lee del catálogo
    CHECK(densityLabel(Density::Touch) != "Táctil");
    CHECK(i18n::tr("app.settings.midi.scan") != "Buscar dispositivos");
    CHECK(themeLabel(ThemeMode::Dark) != "Clásico oscuro");
    CHECK(describeMidiSource(source(MidiSourceKind::ProgramChange, 1, 5)) != "PC 5 · canal 1");
    CHECK(agoText(5'000) != "hace 5 s");
    CHECK(engineStateText(EngineState::Running) != "En marcha");
    CHECK(loopbackShowText().find("SHOW") != std::string::npos);
    auto contains = [](const std::string& text, const std::vector<std::string>& spanishWords)
    {
        for (const auto& w : spanishWords)
            if (text.find(w) != std::string::npos)
                return true;
        return false;
    };
    const std::vector<std::string> spanish = {"Aplicaci", "cualquier", "muestras", "Cerrar", "Dispositivo", " canal "};
    DataInfo info;
    CHECK_FALSE(contains(describeVersions(info), spanish));
    CHECK_FALSE(contains(describeMidiSource(source(MidiSourceKind::Note, 0, 36, 2)), spanish));
    CHECK_FALSE(contains(bufferText(64, 48000.0), spanish));
    CHECK_FALSE(contains(causeSentence(Cause::Overload, false), {"Los plugins", "Suele ser"}));
    CHECK_FALSE(contains(describePairing(PairingInputs{}).status, {"La red local", "cerrada"}));
}
