// WS-034: logica pura de la pantalla I/O (textos, geometria de la matriz de patch y enumerador de dispositivos fuera
// del hilo de UI) sin JUCE. Nombres solo ASCII (ctest en Windows).

#include "IoTestSupport.h"

#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

using namespace io_test;

namespace
{
std::unique_ptr<MockEngine> loadEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::FixtureOnly, kReferenceLimits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}
} // namespace

TEST_CASE("IoLogic: textos de tasa, buffer, latencia y estado", "[ui][io]")
{
    CHECK(sampleRateText(48000.0) == "48 kHz");
    CHECK(sampleRateText(44100.0) == "44,1 kHz");
    CHECK(sampleRateText(96000.0) == "96 kHz");
    CHECK(sampleRateText(0.0) == "-");
    CHECK(bufferText(64, 48000.0) == "64 muestras (1,3 ms)");
    CHECK(bufferText(256, 0.0) == "256 muestras");
    CHECK(bufferText(0, 48000.0) == "-");
    CHECK(latencyMsText(5.3f) == "5,3 ms");
    CHECK(latencyMsText(0.0f) == "sin dato");
    CHECK(engineStateText(EngineState::Running) == "En marcha");
    CHECK(engineStateText(EngineState::Starting) == "Abriendo...");
    CHECK(engineStateText(EngineState::Closed) == "Detenido");
    CHECK(engineStateText(EngineState::Error) == "Error");
}

TEST_CASE("IoLogic: el texto del loopback cubre sus cuatro fases", "[ui][io]")
{
    LoopbackResult r;
    CHECK(loopbackText(r, 48000.0) == "Sin medir");
    r.phase = LoopbackPhase::Measuring;
    CHECK(loopbackText(r, 48000.0) == "Midiendo...");
    r.phase = LoopbackPhase::Done;
    r.latencyMs = 5.3f;
    r.latencySamples = 254;
    CHECK(loopbackText(r, 48000.0) == "5,3 ms (254 muestras)");
    r.latencySamples = 0; // sin muestras informadas: se deducen de la tasa
    CHECK(loopbackText(r, 48000.0) == "5,3 ms (254 muestras)");
    r.phase = LoopbackPhase::NoSignal;
    CHECK(loopbackText(r, 48000.0).rfind("Sin se", 0) == 0);
}

TEST_CASE("IoLogic: el desglose de tres cifras y los textos con canales (WS-054 b)", "[ui][io]")
{
    LoopbackResult r;
    r.phase = LoopbackPhase::Done;
    r.latencyMs = 5.3f;
    r.latencySamples = 254;
    CHECK(loopbackBreakdown(r, 48000.0).empty()); // sin desglose (mock antiguo o motor sin el campo)
    r.detailed = true;
    r.reportedMs = 4.0f;
    r.hostAddedSamples = 62;
    const auto rows = loopbackBreakdown(r, 48000.0);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].first == "Total");
    CHECK(rows[0].second == "5,3 ms (254 muestras)");
    CHECK(rows[1].second == "4,0 ms");
    CHECK(rows[2].second == "1,3 ms (62 muestras)");
    r.hostAddedSamples = 0; // el caso ideal de la checklist: el host no anade nada
    CHECK(loopbackBreakdown(r, 48000.0)[2].second == "0,0 ms (0 muestras)");
    r.hostAddedSamples = -5; // el driver informa de mas
    CHECK(loopbackBreakdown(r, 48000.0)[2].second == "−0,1 ms (−5 muestras)");

    LoopbackResult none;
    none.phase = LoopbackPhase::NoSignal;
    none.output = 2;
    none.input = 3;
    CHECK(loopbackText(none, 48000.0) == "Sin se\xC3\xB1"
                                         "al: conecta un cable de la salida 2 a la entrada 3");
    LoopbackResult cancelled;
    cancelled.error = "medida cancelada";
    CHECK(loopbackText(cancelled, 48000.0) == "Medida cancelada");
    CHECK_FALSE(loopbackShowText().empty());
}

TEST_CASE("IoLogic: etiquetas de canales fisicos y patch del motor simulado", "[ui][io]")
{
    CHECK(physicalLabel({"Mic 1", "Mic 2"}, 2) == "2  Mic 2");
    CHECK(physicalLabel({"Mic 1", ""}, 2) == "2");
    CHECK(physicalLabel({}, 5) == "5");

    auto engine = loadEngine();
    const auto& st = engine->state();
    const int total = static_cast<int>(st.io.inputNames.size());
    REQUIRE(total > 0);
    const int freeBefore = unassignedPhysicalCount(st, true);
    const auto channel = st.channels[0].id;
    // Busca una entrada que ningun canal use y asignala.
    int target = 0;
    for (int p = 1; p <= total && target == 0; ++p)
    {
        bool used = false;
        for (const auto& c : st.channels)
            used = used || patchHas(c, p, true);
        if (!used)
            target = p;
    }
    REQUIRE(target > 0);
    REQUIRE(engine->setPatchInput(channel, target, true) == CommandResult::Ok);
    CHECK(patchHas(engine->state().channels[0], target, true));
    CHECK(unassignedPhysicalCount(engine->state(), true) == freeBefore - 1);
}

TEST_CASE("IoLogic: la prueba de acierto de la matriz distingue celdas, cabeceras y exterior", "[ui][io]")
{
    PatchGeometry g;
    g.rowHeaderWidth = 100;
    g.columnHeaderHeight = 40;
    g.cellWidth = 80;
    g.cellHeight = 50;
    g.rows = 3;
    g.columns = 4;
    CHECK(g.totalWidth() == 420);
    CHECK(g.totalHeight() == 190);
    CHECK(hitTestPatch(g, 101, 41) == PatchHit{1, 0});
    CHECK(hitTestPatch(g, 179, 89) == PatchHit{1, 0});
    CHECK(hitTestPatch(g, 180, 90) == PatchHit{2, 1});
    CHECK(hitTestPatch(g, 419, 189) == PatchHit{3, 3});
    CHECK_FALSE(hitTestPatch(g, 99, 100).has_value());  // cabecera de filas
    CHECK_FALSE(hitTestPatch(g, 150, 39).has_value());  // cabecera de columnas
    CHECK_FALSE(hitTestPatch(g, 420, 100).has_value()); // a la derecha
    CHECK_FALSE(hitTestPatch(g, 150, 190).has_value()); // debajo
    CHECK_FALSE(hitTestPatch(PatchGeometry{}, 10, 10).has_value());
}

TEST_CASE("IoLogic: el error de un dispositivo se resume y el driver sin interfaz sale como desconectada", "[ui][io]")
{
    CHECK(deviceErrorText("").empty());
    CHECK(deviceErrorText("No device is connected to the PC.") == "desconectada");
    CHECK(deviceErrorText("el dispositivo esta desconectado") == "desconectada");
    CHECK(deviceErrorText("El driver no se inicializa") == "con error");

    AudioDeviceInfo info;
    info.name = "Volt";
    CHECK(deviceSummaryText(info).empty()); // solo el nombre: sin detalle todavia
    info.inputNames = {"In 1", "In 2"};
    info.outputNames = {"Out 1"};
    info.sampleRates = {48000.0};
    CHECK(deviceSummaryText(info) == "2 ent / 1 sal");
    info.error = "No device is connected to the PC.";
    CHECK(deviceSummaryText(info) == "desconectada");
}

TEST_CASE("IoLogic: audio.setDevice lleva entrada y salida por separado", "[ui][io]")
{
    IoState io;
    io.backend = "Windows Audio";
    io.inputDevice = "Microfono";
    io.outputDevice = "Altavoces";
    io.deviceName = "Altavoces";
    auto setup = makeSetDeviceSetup(io, 96000.0, 128);
    CHECK(setup.backend == "Windows Audio");
    CHECK(setup.inputDevice == "Microfono");
    CHECK(setup.outputDevice == "Altavoces");
    CHECK(setup.sampleRate == 96000.0);
    CHECK(setup.bufferSize == 128);
    CHECK(setup.inputChannels.empty()); // vacio = los dos primeros de cada lado (WS-022)
    CHECK(setup.outputChannels.empty());

    // Un motor anterior a WS-022 solo publica deviceName: vale para los dos lados.
    IoState legacy;
    legacy.backend = "ASIO";
    legacy.deviceName = "Volt";
    setup = makeSetDeviceSetup(legacy, 48000.0, 64);
    CHECK(setup.inputDevice == "Volt");
    CHECK(setup.outputDevice == "Volt");
}

TEST_CASE("IoLogic: la configuracion desde una descripcion conserva tasa y buffer si el par los ofrece", "[ui][io]")
{
    AudioDeviceDescription d;
    d.backend = "Windows Audio";
    d.inputDevice = "Microfono";
    d.outputDevice = "Altavoces";
    d.sampleRates = {44100.0, 48000.0};
    d.bufferSizes = {128, 480};
    d.defaultSampleRate = 48000.0;
    d.defaultBufferSize = 480;
    auto setup = makeSetupFromDescription(d, 44100.0, 128);
    CHECK(setup.sampleRate == 44100.0);
    CHECK(setup.bufferSize == 128);
    CHECK(setup.inputDevice == "Microfono");
    CHECK(setup.outputDevice == "Altavoces");

    setup = makeSetupFromDescription(d, 96000.0, 64); // no las ofrece: los defectos del par
    CHECK(setup.sampleRate == 48000.0);
    CHECK(setup.bufferSize == 480);

    d.defaultSampleRate = 0.0;
    d.defaultBufferSize = 0;
    setup = makeSetupFromDescription(d, 96000.0, 64); // sin defectos: el primero de la lista
    CHECK(setup.sampleRate == 44100.0);
    CHECK(setup.bufferSize == 128);
}

TEST_CASE("IoScanner: publica tipos y dispositivos y termina", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    CHECK_FALSE(scanner->scanning());
    CHECK(scanner->revision() == 0);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    const auto catalog = scanner->catalog();
    REQUIRE(catalog.entries.size() == 2);
    CHECK(catalog.error.empty());
    REQUIRE(catalog.find("ASIO") != nullptr);
    CHECK(catalog.find("ASIO")->scanned);
    REQUIRE(catalog.find("ASIO")->devices.size() == 2);
    CHECK(catalog.find("ASIO")->devices[0].name == kVolt);
    CHECK(catalog.find("Windows Audio")->devices.size() == 5); // 2 salidas y 3 entradas, cada nombre una vez
    CHECK(catalog.find("CoreAudio") == nullptr);
    CHECK(scanner->revision() > 0);
}

TEST_CASE("IoScanner: ASIO se lista como los demas tipos y sin pedirlo aparte", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    const auto catalog = scanner->catalog();
    REQUIRE(catalog.find("ASIO") != nullptr);
    CHECK(catalog.find("ASIO")->scanned);
    CHECK(catalog.find("Windows Audio")->scanned);
    CHECK(state->listCalls == 2);     // una lectura de nombres por tipo, ninguna mas
    CHECK(state->describeCalls == 0); // listar no describe: no carga drivers
}

TEST_CASE("IoScanner: Windows Audio separa entradas y salidas y ASIO es duplex", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    const auto catalog = scanner->catalog();

    const auto* wasapi = catalog.find("Windows Audio");
    REQUIRE(wasapi != nullptr);
    CHECK(wasapi->separate);
    CHECK(wasapi->inputs == std::vector<std::string>{"Microfono", "Linea", "Sin datos"});
    CHECK(wasapi->outputs == std::vector<std::string>{"Altavoces", "Auriculares"});
    CHECK(wasapi->defaultInput == "Microfono");
    CHECK(wasapi->defaultOutput == "Altavoces");
    const auto* speakers = wasapi->findDevice("Altavoces");
    REQUIRE(speakers != nullptr);
    CHECK(speakers->isOutput);
    CHECK_FALSE(speakers->isInput);
    const auto* mic = wasapi->findDevice("Microfono");
    REQUIRE(mic != nullptr);
    CHECK(mic->isInput);
    CHECK_FALSE(mic->isOutput);

    const auto* asio = catalog.find("ASIO");
    REQUIRE(asio != nullptr);
    CHECK_FALSE(asio->separate);
    CHECK(asio->defaultInput.empty()); // ASIO no tiene dispositivo del sistema
    const auto* volt = asio->findDevice(kVolt);
    REQUIRE(volt != nullptr);
    CHECK(volt->isInput);
    CHECK(volt->isOutput);
}

TEST_CASE("IoScanner: el detalle bajo demanda trae los canales y marca el driver sin interfaz", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    CHECK_FALSE(scanner->scanDetail("ASIO")); // aun no hay catalogo
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK_FALSE(scanner->scanDetail("CoreAudio")); // tipo inexistente
    REQUIRE(scanner->scanDetail("ASIO"));
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));

    const auto catalog = scanner->catalog();
    const auto* asio = catalog.find("ASIO");
    REQUIRE(asio != nullptr);
    CHECK(asio->detailed);
    CHECK(asio->described == 2);
    const auto* volt = asio->findDevice(kVolt);
    REQUIRE(volt != nullptr);
    CHECK(volt->error.empty());
    CHECK(volt->inputNames.size() == 2);
    CHECK(volt->outputNames.size() == 2);
    CHECK(deviceSummaryText(*volt) == "2 ent / 2 sal");
    const auto* gone = asio->findDevice(kUnplugged);
    REQUIRE(gone != nullptr);
    CHECK_FALSE(gone->error.empty());
    CHECK(deviceSummaryText(*gone) == "desconectada");
    // El otro tipo sigue solo con nombres.
    CHECK_FALSE(catalog.find("Windows Audio")->detailed);
    CHECK(catalog.find("Windows Audio")->described == 0);
}

TEST_CASE("IoScanner: start vuelve de inmediato aunque enumerar tarde y la UI sigue respondiendo", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    state->sleepMs = 250; // cada tipo tarda: 500 ms en total
    auto scanner = makeScanner(state);
    auto engine = loadEngine();

    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(scanner->start());
    const auto startMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(startMs < 100); // el hilo que llama no espera a la enumeracion
    CHECK(scanner->scanning());

    // Mientras "busca", el hilo de UI sigue atendiendo comandos y consultas.
    int answered = 0;
    while (scanner->scanning() && answered < 1000)
    {
        CHECK(engine->setBufferSize(128) != CommandResult::Locked);
        CHECK(engine->setBufferSize(64) != CommandResult::Locked);
        (void)scanner->catalog();
        ++answered;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(answered > 10);
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(state->listCalls == 2);
}

TEST_CASE("IoScanner: el resultado es parcial mientras se enumera el segundo tipo", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    state->gate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return scanner->currentBackend() == "Windows Audio"; }));
    auto partial = scanner->catalog();
    REQUIRE(partial.entries.size() == 2);
    CHECK(partial.find("ASIO")->scanned);
    CHECK_FALSE(partial.find("Windows Audio")->scanned);
    CHECK(scanner->scanning());
    state->gate->release();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(scanner->catalog().find("Windows Audio")->scanned);
    CHECK(scanner->currentBackend().empty());
}

TEST_CASE("IoScanner: no admite dos busquedas a la vez y se puede repetir al acabar", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    state->gate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    CHECK_FALSE(scanner->start());
    state->gate->release();
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(scanner->catalog().entries.size() == 2);
    CHECK(state->listCalls == 4);
}

TEST_CASE("IoScanner: un fallo del enumerador queda como error y no deja la busqueda colgada", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    state->throwOnList = true;
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK_FALSE(scanner->catalog().error.empty());

    DeviceScanner none([]() -> std::unique_ptr<IDeviceLister> { return nullptr; });
    REQUIRE(none.start());
    REQUIRE(waitFor([&] { return !none.scanning(); }));
    CHECK_FALSE(none.catalog().error.empty());
}

TEST_CASE("IoScanner: el enumerador se crea en el hilo de trabajo y no en el de UI", "[ui][io][scanner]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(state->factoryThread != std::this_thread::get_id());
}

namespace
{
AudioDeviceSetup pair(const std::string& backend, const std::string& input, const std::string& output)
{
    AudioDeviceSetup setup;
    setup.backend = backend;
    setup.inputDevice = input;
    setup.outputDevice = output;
    return setup;
}
} // namespace

TEST_CASE("IoDescribe: describe vuelve de inmediato y se resuelve en el hilo de trabajo", "[ui][io][describe]")
{
    auto state = std::make_shared<FakeState>();
    state->describeSleepMs = 150;
    auto scanner = makeScanner(state);
    CHECK(scanner->describeState().status == DescribeStatus::Idle);

    const auto t0 = std::chrono::steady_clock::now();
    const auto id = scanner->describe(pair("Windows Audio", "Microfono", "Altavoces"));
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 100);
    CHECK(id != 0);
    auto current = scanner->describeState();
    CHECK(current.id == id);
    CHECK(current.status == DescribeStatus::Pending); // "buscando..."

    REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Ok; }));
    current = scanner->describeState();
    CHECK(current.description.inputNames.size() == 2);
    CHECK(current.description.outputNames.size() == 2);
    CHECK(current.description.inputDevice == "Microfono");
    CHECK(current.description.method == DescribeMethod::DeviceObject);
    CHECK(state->factoryThread != std::this_thread::get_id());
}

TEST_CASE("IoDescribe: vence al plazo y la respuesta tardia se descarta", "[ui][io][describe]")
{
    auto state = std::make_shared<FakeState>();
    state->describeGate = std::make_shared<Gate>(); // el driver "se cuelga"
    auto scanner = makeScanner(state);
    scanner->setProbeTimeoutMs(60);
    const auto id = scanner->describe(pair("ASIO", kVolt, kVolt));
    REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::TimedOut; }));
    auto current = scanner->describeState();
    CHECK(current.id == id);
    CHECK_FALSE(current.message.empty());
    const auto revisionAtTimeout = scanner->revision();

    state->describeGate->release(); // el driver contesta tarde
    REQUIRE(waitFor([&] { return state->describeCalls == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    current = scanner->describeState();
    CHECK(current.status == DescribeStatus::TimedOut); // la respuesta tardia no pisa el vencimiento
    CHECK(current.description.inputNames.empty());
    CHECK(scanner->revision() == revisionAtTimeout);
}

TEST_CASE("IoDescribe: cancelar y sustituir descartan la respuesta de la peticion anterior", "[ui][io][describe]")
{
    auto state = std::make_shared<FakeState>();
    state->describeGate = std::make_shared<Gate>();
    auto scanner = makeScanner(state);
    const auto first = scanner->describe(pair("Windows Audio", "Microfono", "Altavoces"));
    REQUIRE(waitFor([&] { return state->describeCalls == 1; })); // el hilo ya esta dentro de la primera
    const auto second = scanner->describe(pair("Windows Audio", "Linea", "Auriculares"));
    CHECK(second > first);
    scanner->cancelDescribe();
    CHECK(scanner->describeState().status == DescribeStatus::Idle);

    state->describeGate->release();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK(scanner->describeState().status == DescribeStatus::Idle); // ni la 1 ni la 2 se publican
    CHECK(state->describeCalls == 1);                               // la 2 se cancelo antes de empezar

    const auto third = scanner->describe(pair("Windows Audio", "Linea", "Altavoces"));
    REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Ok; }));
    const auto current = scanner->describeState();
    CHECK(current.id == third);
    CHECK(current.description.inputDevice == "Linea");
}

TEST_CASE("IoDescribe: un driver que falla queda como Failed con el motivo", "[ui][io][describe]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    scanner->describe(pair("ASIO", kUnplugged, kUnplugged));
    REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Failed; }));
    const auto current = scanner->describeState();
    CHECK(current.message.rfind("Desconectada", 0) == 0);
    CHECK(current.message.find("No device is connected") != std::string::npos);
}

TEST_CASE("IoDescribe: una descripcion pedida se atiende entre los dispositivos de una busqueda de detalle",
          "[ui][io][describe]")
{
    auto state = std::make_shared<FakeState>();
    auto scanner = makeScanner(state);
    REQUIRE(scanner->start());
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    state->describeSleepMs = 200;
    REQUIRE(scanner->scanDetail("ASIO")); // 2 dispositivos, 200 ms cada uno
    REQUIRE(waitFor([&] { return state->describeCalls >= 1; }));
    scanner->describe(pair("Windows Audio", "Microfono", "Altavoces"));
    REQUIRE(waitFor([&] { return scanner->describeState().status == DescribeStatus::Ok; }));
    CHECK(scanner->scanning()); // el detalle aun no ha acabado: la peticion no espero al final de la lista
    REQUIRE(waitFor([&] { return !scanner->scanning(); }));
    CHECK(scanner->catalog().find("ASIO")->detailed);
}

// ---- WS-032 (b): aviso de dispositivo restaurado
// -----------------------------------------------------------------------

TEST_CASE("ws032b io: un audio.setDevice fallido con el anterior restaurado muestra el aviso del motor",
          "[ui][io][ws032b]")
{
    IoState io;
    io.engine = EngineState::Running;
    io.deviceName = "Focusrite USB ASIO";
    io.lastError = "Fallo al abrir 'Volt 2': el dispositivo esta ocupado";
    const auto notice = restoredDeviceNotice(io);
    REQUIRE_FALSE(notice.empty());
    CHECK(notice.find("No se pudo abrir el dispositivo elegido") != std::string::npos);
    CHECK(notice.find("el dispositivo esta ocupado") != std::string::npos);
    CHECK(notice.find("Se mantiene Focusrite USB ASIO") != std::string::npos);
}

TEST_CASE("ws032b io: sin error, o con el motor caido, no hay aviso de dispositivo restaurado", "[ui][io][ws032b]")
{
    IoState io;
    io.engine = EngineState::Running;
    io.deviceName = "Focusrite USB ASIO";
    CHECK(restoredDeviceNotice(io).empty()); // en marcha y sin error
    // Con el motor en Error o DeviceLost el error ya se muestra en su fila propia.
    io.lastError = "el driver no responde";
    for (const auto state : {EngineState::Error, EngineState::DeviceLost, EngineState::Closed, EngineState::Starting})
    {
        io.engine = state;
        CHECK(restoredDeviceNotice(io).empty());
    }
    // Sin nombre de dispositivo no se inventa "se mantiene".
    io.engine = EngineState::Running;
    io.deviceName.clear();
    const auto notice = restoredDeviceNotice(io);
    CHECK(notice.find("el driver no responde") != std::string::npos);
    CHECK(notice.find("Se mantiene") == std::string::npos);
}

TEST_CASE("ws067 io: destruir el enumerador con una descripcion pendiente cierra limpio", "[ui][io][ws067]")
{
    auto state = std::make_shared<FakeState>();
    state->describeGate = std::make_shared<Gate>();
    std::thread releaser;
    {
        DeviceScanner scanner([state]() -> std::unique_ptr<IDeviceLister>
                              { return std::make_unique<FakeLister>(state); });
        REQUIRE(scanner.start());
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (scanner.scanning() && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        AudioDeviceSetup setup;
        setup.backend = "Windows Audio";
        setup.inputDevice = "Microfono";
        scanner.describe(setup);
        while (state->describeCalls.load() == 0 && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        REQUIRE(state->describeCalls.load() == 1);
        // La descripcion sigue en curso (retenida) al salir del ambito: el destructor espera al hilo, que acaba al
        // abrirse la puerta, y descarta la respuesta tardia sin tocar memoria liberada.
        releaser = std::thread(
            [gate = state->describeGate]
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                gate->release();
            });
    }
    releaser.join();
    SUCCEED("el enumerador se destruyo con la descripcion pendiente");
}

TEST_CASE("ws067 io: destruir el enumerador tras cancelar la descripcion o sin haber arrancado", "[ui][io][ws067]")
{
    auto state = std::make_shared<FakeState>();
    {
        DeviceScanner idle([state]() -> std::unique_ptr<IDeviceLister> { return std::make_unique<FakeLister>(state); });
    }
    {
        DeviceScanner scanner([state]() -> std::unique_ptr<IDeviceLister>
                              { return std::make_unique<FakeLister>(state); });
        AudioDeviceSetup setup;
        setup.backend = "Windows Audio";
        setup.inputDevice = "Microfono";
        scanner.describe(setup);
        scanner.cancelDescribe();
    }
    SUCCEED("sin bloqueos ni accesos invalidos");
}
