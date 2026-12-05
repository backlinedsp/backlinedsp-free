// WS-034: pantalla I/O con widgets JUCE sin ventana, conectada a MockEngine y a un enumerador falso. Solo ASCII.

#include "IoTestSupport.h"

#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

using namespace io_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

/// Hace de bucle de UI: refresca la pantalla (lo que haria su temporizador) hasta que la descripcion pedida acabe.
template <typename ScreenT> bool settle(ScreenT& s, int timeoutMs = 5000)
{
    return waitFor(
        [&]
        {
            s.view.refresh();
            return !s.view.describePending();
        },
        timeoutMs);
}

struct Screen
{
    explicit Screen(MockEngine& e, std::shared_ptr<DeviceScanner> scanner = nullptr, Density d = Density::Normal,
                    ThemeMode mode = ThemeMode::Dark)
        : engine(e), view(e, std::move(scanner))
    {
        view.setStyle(Theme(mode), d);
        view.setSize(1280, 720);
        engine.setListener([this](const RackChange&) { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String&) { last = r; };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.refresh();
    }
    ~Screen()
    {
        engine.setListener({});
    }
    MockEngine& engine;
    IoView view;
    CommandResult last = CommandResult::Ok;
    juce::String status;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "IoUI: tocar una celda de entrada asigna y quita la conexion", "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const auto total = static_cast<int>(engine->state().io.inputNames.size());
    REQUIRE(total >= 8);
    CHECK_FALSE(s.view.patch().inputs().cellAssigned(8, 1));
    s.view.patch().inputs().tapCell(8, 1);
    CHECK(s.last == CommandResult::Ok);
    CHECK(patchHas(engine->state().channels[1], 8, true));
    CHECK(s.view.patch().inputs().cellAssigned(8, 1));
    s.view.patch().inputs().tapCell(8, 1);
    CHECK_FALSE(patchHas(engine->state().channels[1], 8, true));
    CHECK_FALSE(s.view.patch().inputs().cellAssigned(8, 1));
}

TEST_CASE_METHOD(JuceFixture, "IoUI: tocar una celda de salida asigna y quita la conexion", "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.patch().outputs().tapCell(7, 0);
    CHECK(patchHas(engine->state().channels[0], 7, false));
    CHECK(s.view.patch().outputs().cellAssigned(7, 0));
    s.view.patch().outputs().tapCell(7, 0);
    CHECK_FALSE(patchHas(engine->state().channels[0], 7, false));
}

TEST_CASE_METHOD(JuceFixture, "IoUI: un canal fisico inexistente o un canal fuera de rango no cambian nada",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const auto before = engine->state().channels;
    s.view.tapInput(0, 99);
    CHECK(s.last == CommandResult::Invalid);
    s.view.tapOutput(99, 1); // canal del rack inexistente: ni se manda el comando
    CHECK(engine->state().channels == before);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: la matriz tiene una fila por canal fisico y una columna por canal",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const auto geo = s.view.patch().inputs().geometry();
    CHECK(geo.rows == static_cast<int>(engine->state().io.inputNames.size()));
    CHECK(geo.columns == static_cast<int>(engine->state().channels.size()));
    CHECK(s.view.patch().inputs().getHeight() == geo.totalHeight());
}

TEST_CASE_METHOD(JuceFixture, "IoUI: con SHOW activo dispositivo, tasa, buffer, patch y loopback quedan bloqueados",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    REQUIRE(s.view.deviceRowCount() > 0);

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    REQUIRE(s.view.showLocked());
    const auto rate = engine->state().sampleRate;
    const auto buffer = engine->state().bufferSize;
    const auto deviceName = engine->state().io.deviceName;
    const auto channels = engine->state().channels;

    s.view.chooseSampleRate(96000.0);
    CHECK(s.last == CommandResult::Locked);
    s.view.chooseBufferSize(256);
    CHECK(s.last == CommandResult::Locked);
    s.view.chooseDevice(0);
    CHECK(s.last == CommandResult::Locked);
    s.view.tapInput(0, 8);
    CHECK(s.last == CommandResult::Locked);
    s.view.tapOutput(0, 8);
    CHECK(s.last == CommandResult::Locked);
    s.view.startLoopback();
    CHECK(s.last == CommandResult::Locked);
    s.view.rescan();
    CHECK(s.last == CommandResult::Locked);

    CHECK(engine->state().sampleRate == rate);
    CHECK(engine->state().bufferSize == buffer);
    CHECK(engine->state().io.deviceName == deviceName);
    CHECK(engine->state().channels == channels);
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Idle);

    // Lo bloqueado se ve atenuado.
    CHECK(s.view.rescanButton().getAlpha() < 1.0f);
    CHECK(s.view.loopbackButton().getAlpha() < 1.0f);
    CHECK(s.view.deviceRow(0)->getAlpha() < 1.0f);
    CHECK(s.view.rateChip(0)->getAlpha() < 1.0f);
    CHECK(s.view.patch().inputs().getAlpha() < 1.0f);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: con SHOW activo reiniciar xruns sigue operativo", "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    engine->injectXruns(7);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.resetXruns();
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().io.xruns == 0);
    CHECK(s.view.resetButton().getAlpha() < 1.0f); // sin xruns el boton se atenua (no hay nada que reiniciar)
}

TEST_CASE_METHOD(JuceFixture, "IoUI: sin SHOW la tasa y el buffer se cambian desde las pastillas", "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    CHECK(s.view.rateChipCount() == static_cast<int>(engine->state().io.sampleRates.size()));
    s.view.chooseSampleRate(96000.0);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().sampleRate == 96000.0);
    s.view.chooseBufferSize(128);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().bufferSize == 128);
    s.view.chooseSampleRate(12345.0);
    CHECK(s.last == CommandResult::Invalid);
    CHECK(engine->state().sampleRate == 96000.0);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: midiendo muestra Cancelar y cancelar vuelve a reposo con el motivo (WS-054 b)",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    CHECK_FALSE(s.view.cancelLoopbackButton().isVisible());
    s.view.startLoopback();
    s.view.refresh();
    CHECK(s.view.cancelLoopbackButton().isVisible());
    CHECK(s.view.cancelLoopbackButton().getHeight() >= minTouchTarget(Density::Normal));
    s.view.cancelLoopback();
    CHECK(s.last == CommandResult::Ok);
    s.view.refresh();
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Idle);
    CHECK(engine->state().io.loopback.error == "medida cancelada");
    CHECK_FALSE(s.view.cancelLoopbackButton().isVisible());
    CHECK(s.view.loopbackButton().getAlpha() == 1.0f);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: el resultado trae el desglose y en SHOW el boton explica el motivo (WS-054 b)",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine, nullptr, Density::Touch);
    s.view.startLoopback();
    engine->update(0.1);
    s.view.refresh();
    const auto& r = engine->state().io.loopback;
    REQUIRE(r.phase == LoopbackPhase::Done);
    CHECK(loopbackBreakdown(r, engine->state().sampleRate).size() == 3);
    CHECK_FALSE(s.view.cancelLoopbackButton().isVisible());
    CHECK(s.view.loopbackButton().getHeight() >= minTouchTarget(Density::Touch));

    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    CHECK(s.view.loopbackButton().getAlpha() < 1.0f);
    CHECK(s.view.loopbackButton().getTitle().containsIgnoreCase("SHOW"));
    s.view.startLoopback();
    CHECK(s.last == CommandResult::Locked);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: el loopback pasa de midiendo a resultado y xruns se reinicia", "[ui][io][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.startLoopback();
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Measuring);
    CHECK(s.view.loopbackButton().getAlpha() < 1.0f); // no se puede lanzar otra mientras mide
    engine->update(0.1);
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Done);
    s.view.refresh();
    CHECK(s.view.loopbackButton().getAlpha() == 1.0f);

    engine->injectXruns(12);
    CHECK(s.view.resetButton().getAlpha() == 1.0f);
    s.view.resetXruns();
    CHECK(engine->state().io.xruns == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "IoUI: un tipo duplex (ASIO) muestra una lista y elegir un dispositivo describe el par y lo aplica",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    CHECK(s.view.deviceRowCount() == 0);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    CHECK(s.view.backendCount() == 2);
    CHECK(s.view.browsedBackend() == "ASIO"); // el tipo actual ("Simulado") no existe: cae al primero
    CHECK_FALSE(s.view.separateMode());
    REQUIRE(s.view.deviceRowCount() == 2);
    CHECK(s.view.inputRowCount() == 0);
    CHECK(s.view.deviceRow(0)->getTitle().contains("Universal Audio Volt"));

    // WS-222: misma carrera que en `ws114c widget: Dispositivo lists the types...`: sin puerta, la descripción puede
    // llegar antes de que `chooseDevice` devuelva el control. Con la puerta cerrada «pendiente» está garantizado.
    state->describeGate = std::make_shared<Gate>();
    s.view.chooseDevice(0);
    CHECK(s.view.describePending()); // "buscando...": vuelve de inmediato, aun no se ha aplicado
    state->describeGate->release();
    REQUIRE(settle(s));
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().io.deviceName == kVolt);
    CHECK(engine->state().io.inputDevice == kVolt);
    CHECK(engine->state().io.outputDevice == kVolt);
    CHECK(engine->state().io.inputNames.size() == 2);
    CHECK(s.view.patch().inputs().geometry().rows == 2);
    CHECK(s.view.describeInfo().isEmpty());
}

TEST_CASE_METHOD(JuceFixture,
                 "IoUI: un tipo con entradas y salidas separadas muestra dos listas y cada una cambia su lado",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.selectBackend("Windows Audio");
    CHECK(s.view.separateMode());
    CHECK(s.view.deviceRowCount() == 0);
    REQUIRE(s.view.inputRowCount() == 3);
    REQUIRE(s.view.outputRowCount() == 2);
    CHECK(s.view.inputRow(0)->getTitle().contains("Microfono"));
    CHECK(s.view.outputRow(1)->getTitle().contains("Auriculares"));

    // Entrada "Linea": la salida se toma del sistema (Altavoces) porque aun no hay dispositivo de este tipo.
    s.view.chooseInput(1);
    REQUIRE(settle(s));
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->state().io.backend == "Windows Audio");
    CHECK(engine->state().io.inputDevice == "Linea");
    CHECK(engine->state().io.outputDevice == "Altavoces");
    CHECK(s.view.inputRow(1)->summary().empty());

    // Cambiar solo la salida conserva la entrada elegida.
    s.view.chooseOutput(1);
    REQUIRE(settle(s));
    CHECK(engine->state().io.inputDevice == "Linea");
    CHECK(engine->state().io.outputDevice == "Auriculares");
    REQUIRE(state->described.size() == 2);
    CHECK(state->described[1].inputDevice == "Linea");
    CHECK(state->described[1].outputDevice == "Auriculares");
}

TEST_CASE_METHOD(JuceFixture, "IoUI: un dispositivo sin canales ni tasas no se aplica y el estado queda como estaba",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.selectBackend("Windows Audio");
    const auto deviceName = engine->state().io.deviceName;
    s.view.chooseInput(2); // "Sin datos": se describe sin canales y el motor lo rechaza
    REQUIRE(settle(s));
    CHECK(s.last == CommandResult::Invalid);
    CHECK(engine->state().io.deviceName == deviceName);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: un driver desconectado se explica y no cambia nada", "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    REQUIRE(s.view.deviceRowCount() == 2);
    CHECK(s.view.deviceRow(1)->summary() == "entrada y salida"); // sin detalle: se sabe de que lado sirve

    // "Ver detalle" describe cada dispositivo del tipo y la fila pasa a decir "desconectada".
    s.view.requestDetail();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    CHECK(s.view.deviceRow(0)->summary() == "2 ent / 2 sal");
    CHECK(s.view.deviceRow(1)->summary() == "desconectada");

    const auto deviceName = engine->state().io.deviceName;
    s.view.chooseDevice(1);
    REQUIRE(settle(s));
    CHECK(s.view.describeInfo().containsIgnoreCase("Desconectada"));
    CHECK(engine->state().io.deviceName == deviceName); // no se aplico
    CHECK_FALSE(s.view.describePending());
}

TEST_CASE_METHOD(JuceFixture, "IoUI: si el driver no responde en el plazo se avisa y la pantalla sigue respondiendo",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    state->describeGate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    scanner->setProbeTimeoutMs(80);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    const auto deviceName = engine->state().io.deviceName;

    s.view.chooseDevice(0);
    CHECK(s.view.describePending());
    CHECK(s.view.describeInfo().containsIgnoreCase("Describiendo"));
    s.view.tapInput(0, 8); // mientras espera, el resto de la pantalla atiende comandos
    CHECK(s.last == CommandResult::Ok);
    REQUIRE(settle(s));
    CHECK(s.view.describeInfo().containsIgnoreCase("respondi"));
    CHECK(engine->state().io.deviceName == deviceName);
    state->describeGate->release(); // la respuesta tardia se descarta
}

TEST_CASE_METHOD(JuceFixture, "IoUI: el modo SHOW activado mientras se describe impide aplicar el dispositivo",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    state->describeGate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    const auto deviceName = engine->state().io.deviceName;
    s.view.chooseDevice(0);
    REQUIRE(s.view.describePending());
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    state->describeGate->release();
    REQUIRE(settle(s));
    CHECK(s.last == CommandResult::Locked);
    CHECK(engine->state().io.deviceName == deviceName);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: mientras busca muestra el aviso y la pantalla sigue respondiendo",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    state->gate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return scanner->currentBackend() == "Windows Audio"; }));
    s.view.refresh();
    CHECK(s.view.scanning());
    CHECK(s.view.backendCount() == 2);

    // La enumeracion esta bloqueada en el segundo tipo y la pantalla atiende comandos con normalidad.
    s.view.selectBackend("Windows Audio");
    CHECK(s.view.deviceRowCount() == 0);
    CHECK(s.view.deviceListInfo().containsIgnoreCase("Buscando"));
    s.view.tapInput(0, 8);
    CHECK(s.last == CommandResult::Ok);
    s.view.chooseSampleRate(96000.0);
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.view.scanning());

    state->gate->release();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    CHECK_FALSE(s.view.scanning());
    CHECK(s.view.inputRowCount() == 3); // Windows Audio separa entradas y salidas
    CHECK(s.view.outputRowCount() == 2);
    CHECK(s.view.deviceListInfo().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "IoUI: con SHOW activo no se lanza ninguna enumeracion al abrir la pantalla",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    CHECK_FALSE(scanner->scanning());
    CHECK(scanner->revision() == 0);
    CHECK(state->listCalls == 0);
    CHECK(s.view.deviceListInfo().containsIgnoreCase("SHOW"));
}

TEST_CASE_METHOD(JuceFixture, "IoUI: los objetivos tactiles miden al menos 44 px en Normal y 56 px en Tactil",
                 "[ui][io][widget]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine();
        auto state = std::make_shared<FakeState>();
        auto scanner = makeScanner(state);
        Screen s(*engine, scanner, density);
        s.view.ensureScanned();
        REQUIRE(waitFor([&] { return !scanner->scanning(); }));
        s.view.refresh();
        const int minimum = minTouchTarget(density);
        INFO(densityName(density));
        CHECK(s.view.rateChip(0)->getHeight() >= minimum);
        CHECK(s.view.rateChip(0)->getWidth() >= minimum);
        CHECK(s.view.deviceRow(0)->getHeight() >= minimum);
        CHECK(s.view.detailButton().getHeight() >= minimum);
        CHECK(s.view.loopbackButton().getHeight() >= minimum);
        CHECK(s.view.resetButton().getHeight() >= minimum);
        CHECK(s.view.rescanButton().getHeight() >= minimum);
        const auto geo = s.view.patch().inputs().geometry();
        CHECK(geo.cellHeight >= minimum);
        CHECK(geo.cellWidth >= minimum);
        s.view.selectBackend("Windows Audio"); // las listas separadas de entradas y salidas tambien
        CHECK(s.view.inputRow(0)->getHeight() >= minimum);
        CHECK(s.view.outputRow(0)->getHeight() >= minimum);
    }
}

TEST_CASE_METHOD(JuceFixture, "IoUI: la vista Rack abre la pantalla I/O, alterna con snapshots y vuelve",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    RackViewOptions options;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setSize(1280, 800);

    CHECK_FALSE(rack.ioVisible());
    CHECK(rack.runAction("view:io") == "ok");
    REQUIRE(rack.ioVisible());
    CHECK_FALSE(rack.snapshotsVisible());
    CHECK(rack.runAction("io:in:2:8") == "ok");
    CHECK(patchHas(engine->state().channels[1], 8, true));
    CHECK(rack.runAction("io:rate:96000") == "ok");
    CHECK(engine->state().sampleRate == 96000.0);
    CHECK(rack.runAction("io:loopback") == "ok");
    CHECK(engine->state().io.loopback.phase == LoopbackPhase::Measuring);

    rack.runAction("view:snapshots");
    CHECK(rack.snapshotsVisible());
    CHECK_FALSE(rack.ioVisible());
    rack.runAction("view:io");
    CHECK(rack.ioVisible());
    CHECK_FALSE(rack.snapshotsVisible());

    // Con SHOW activo la pantalla sigue abierta, pero los cambios se rechazan.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    rack.runAction("io:rate:44100");
    CHECK(engine->state().sampleRate == 96000.0);

    rack.runAction("view:rack");
    CHECK_FALSE(rack.ioVisible());
    CHECK_FALSE(rack.snapshotsVisible());
}

TEST_CASE_METHOD(JuceFixture, "IoUI: Actualizar snapshot queda bloqueado con SHOW y no sobrescribe el snapshot",
                 "[ui][io][snapshots][widget]")
{
    auto engine = loadEngine();
    SnapshotsView view(*engine);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1280, 720);
    CommandResult last = CommandResult::Ok;
    view.onResult = [&](CommandResult r, const juce::String&) { last = r; };
    view.refresh();
    REQUIRE(view.selectedIndex() >= 0);

    // Cambia el estado vivo para que "Actualizar" tuviera algo que sobrescribir.
    REQUIRE(engine->setTrimDb(engine->state().channels[0].id, -9.0f) == CommandResult::Ok);
    const auto before = engine->state().snapshots;
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    view.refresh();
    view.updateSelected();
    CHECK(last == CommandResult::Locked);
    CHECK(engine->state().snapshots == before);

    // Fuera de SHOW si actualiza.
    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    view.refresh();
    view.updateSelected();
    CHECK(last == CommandResult::Ok);
    CHECK_FALSE(engine->state().snapshots == before);
}

TEST_CASE_METHOD(JuceFixture, "IoUI: ASIO se lista con los demas tipos y elegirlo no lanza otra busqueda",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    CHECK(state->listCalls == 2); // los dos tipos, ASIO incluido, en la busqueda inicial
    s.view.selectBackend("Windows Audio");
    s.view.selectBackend("ASIO");
    CHECK_FALSE(scanner->scanning());
    CHECK(state->listCalls == 2);
    REQUIRE(s.view.deviceRowCount() == 2);
    CHECK(s.view.deviceRow(0)->getTitle().contains("Universal Audio Volt"));
    CHECK(state->describeCalls == 0); // listar no describe ni carga drivers
}

TEST_CASE_METHOD(JuceFixture, "IoUI: con SHOW activo Ver detalle y elegir dispositivo no lanzan ninguna descripcion",
                 "[ui][io][widget]")
{
    auto engine = loadEngine();
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    Screen s(*engine, scanner);
    s.view.ensureScanned();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    s.view.refresh();
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.requestDetail();
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(scanner->scanning());
    s.view.chooseDevice(0);
    CHECK(s.last == CommandResult::Locked);
    CHECK(state->describeCalls == 0);
    CHECK(s.view.detailButton().getAlpha() < 1.0f);
}

// ---- WS-032 (b): aviso de dispositivo restaurado en la pantalla I/O
// ----------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws032b io widget: el aviso de dispositivo restaurado ocupa su fila y se va al limpiarlo",
                 "[ui][io][widget][ws032b]")
{
    for (const auto d : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine();
        Screen s(*engine, nullptr, d);
        s.view.setSize(1280, 300); // con scroll: el alto del contenido es el de las filas
        s.view.refresh();
        const int before = s.view.leftContentHeight();
        engine->setIoLastError("Fallo al abrir 'Volt 2': el dispositivo esta ocupado");
        s.view.refresh();
        INFO(densityName(d));
        CHECK(s.view.leftContentHeight() > before); // una fila de aviso nueva, con el motor en marcha
        engine->setIoLastError({});
        s.view.refresh();
        CHECK(s.view.leftContentHeight() == before);
    }
}
