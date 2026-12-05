// WS-179 (c): pánico urgente con el AudioHost real y con la bandeja MIDI (el pedal).
//  - AudioHost (dispositivo simulado en modo manual; TestPlugin a -60 dB con entrada constante 0,5: procesado 0,0005,
//    seco 0,5): la petición llega al audio sin que main toque nada, también durante una reapertura del dispositivo y
//    durante un commit del grafo; sin fuga (ronda 2, M3): el seco suena desde el primer bloque tras la reapertura.
//  - MidiInbox: Note On, CC >= 64 y PC (sólo con el pánico apagado) piden el pánico en push(), en el hilo del
//    productor; Note Off, el learn armado y el PC con el pánico puesto no; con la cola llena el mensaje se pierde pero
//    su petición no (M1); las marcas drenadas con otro UrgentPanic se confirman en el suyo; disparadores reescritos sin
//    parar mientras se empuja (M2).
//  - ControlService publica los bindings de pánico como disparadores (sin los PC con banco ni los que un PC con banco
//    puede tapar) y aplica cada mensaje marcado como activar, sea cual sea el mapa al drenar (H2: contado => aplicado).
// Sin hardware ni ventanas. El hilo del test es main y hace de audio con renderBlocks(). Nombres ASCII.

#include "Ws056Support.h"
#include "backlinedsp/audio/UrgentPanic.h"
#include "backlinedsp/control/ControlMap.h"
#include "backlinedsp/control/MidiInput.h"
#include "control/ControlService.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ws056;

namespace
{
float half(int, std::int64_t)
{
    return 0.5f;
}

constexpr float kQuiet = 0.001f; ///< el procesado (-60 dB) vale 0,0005

RigOptions urgentRig(const std::shared_ptr<UrgentPanic>& urgent, int openDelayMs = 0)
{
    RigOptions options;
    options.input = half;
    options.urgentPanic = urgent;
    options.openDelayMs = openDelayMs;
    return options;
}

/// ch1 (in 1 -> out 1) con el TestPlugin a -60 dB, sonando.
void startQuiet(HostRig& rig)
{
    rig.session.channels = {channel(1, {1}, {1}, {1})};
    rig.session.plugins = {pluginModel(1, testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    REQUIRE(rig.apply(ParamSet{PluginId{1}, ParamId{1001}, 0.0f}).ok());
    const auto out = rig.render(20);
    REQUIRE(out.back() < kQuiet);
}

float peakOf(const std::vector<float>& signal, std::size_t begin = 0, std::size_t end = static_cast<std::size_t>(-1))
{
    float peak = 0.0f;
    for (std::size_t i = begin; i < std::min(end, signal.size()); ++i)
        peak = std::max(peak, std::fabs(signal[i]));
    return peak;
}

float minOf(const std::vector<float>& signal, std::size_t begin = 0)
{
    float result = 1.0e9f;
    for (std::size_t i = begin; i < signal.size(); ++i)
        result = std::min(result, signal[i]);
    return result;
}

AudioDeviceSetup simulatedSetup()
{
    return AudioDeviceSetup{std::string(audio_detail::kSimulatedBackend),
                            std::string(audio_detail::kSimulatedDevice),
                            std::string(audio_detail::kSimulatedDevice),
                            48000.0,
                            64,
                            {},
                            {}};
}

Binding panicBinding(std::string_view source)
{
    Binding binding;
    binding.source = *parseMidiSource(source);
    binding.action.kind = ControlActionKind::Panic;
    return binding;
}

std::vector<UrgentPanicTrigger> pedalTriggers()
{
    return {{MidiKind::Note, 1, 40}, {MidiKind::ControlChange, 0, 64}, {MidiKind::ProgramChange, 2, 9}};
}
} // namespace

// --- AudioHost ---------------------------------------------------------------------------------------------------

TEST_CASE("ws179 host: an urgent request reaches the audio in the next block without main", "[ws179][host][panic]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    HostRig rig(urgentRig(urgent));
    startQuiet(rig);

    urgent->request(); // el hilo de red: ni setPanic ni pump()
    const auto first = rig.render(1);
    CHECK(peakOf(first) > 0.1f); // el primer bloque ya lleva 64 de 240 muestras de la rampa hacia el seco
    const auto second = rig.render(1);
    CHECK(peakOf(second) > 0.25f);
    const auto after = rig.render(4);
    CHECK(after.back() == 0.5f); // seco exacto
    CHECK_FALSE(rig.graphImpl().panic());

    // Main aplica y confirma; después lo apaga: vuelve el procesado.
    rig.host->setPanic(true);
    urgent->acknowledge();
    CHECK(minOf(rig.render(6)) == 0.5f);
    rig.host->setPanic(false);
    CHECK(rig.render(8).back() < kQuiet);
}

TEST_CASE("ws179 host: an urgent request during a device reopen is heard as soon as the device is back",
          "[ws179][host][panic][ws060]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    HostRig rig(urgentRig(urgent, 60)); // open() tarda 60 ms en el hilo de dispositivos
    startQuiet(rig);

    auto answer = std::make_shared<std::optional<std::optional<ErrorInfo>>>();
    rig.host->requestDevice(simulatedSetup(), [answer](std::optional<ErrorInfo> error) { *answer = std::move(error); });
    REQUIRE(rig.pumpUntil([&] { return rig.sim->opening(); }, std::chrono::seconds(5)));
    urgent->request(); // con la reapertura en curso: sin callback, sin renderer
    REQUIRE(rig.pumpUntil([&] { return answer->has_value() && rig.running(); }, std::chrono::seconds(10)));
    REQUIRE_FALSE(answer->value().has_value());

    // Al volver el audio, los bloques arrancan ya en el pánico pedido (M3: prepareToRender lee la petición): el primer
    // bloque es el seco detrás del fundido de entrada del grafo, sin rampa desde el procesado (antes, 64/240 al final
    // del bloque: 0,13).
    const auto back = rig.render(6);
    REQUIRE(back.size() >= 64u);
    CHECK(back[63] > 0.45f);
    CHECK(back.back() == 0.5f);
    CHECK_FALSE(rig.graphImpl().panic());
    rig.host->setPanic(true);
    urgent->acknowledge();
    CHECK(minOf(rig.render(4)) == 0.5f);
    rig.host->setPanic(false);
    CHECK(rig.render(8).back() < kQuiet);
}

TEST_CASE("ws179 host: an urgent request survives a graph commit in main", "[ws179][host][panic]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    HostRig rig(urgentRig(urgent));
    startQuiet(rig);
    urgent->request();
    REQUIRE(rig.render(6).back() == 0.5f);
    const auto generation = rig.generation();

    // Main termina una carga (commit de un grafo nuevo con otro plugin) antes de despachar el pánico.
    REQUIRE(rig.apply(PluginLoad{ChannelId{1}, std::nullopt, testPluginRef()}).ok());
    CHECK(rig.generation() != generation);
    const auto out = rig.render(12);
    CHECK(minOf(out) > 0.4999f); // sin un solo bloque del procesado: el cruce del canal es estable entre grafos
    CHECK(out.back() == 0.5f);
    CHECK_FALSE(rig.graphImpl().panic());

    rig.host->setPanic(true);
    urgent->acknowledge();
    CHECK(minOf(rig.render(4)) == 0.5f);
}

// --- MidiInbox: el pedal ---------------------------------------------------------------------------------------------

namespace
{
/// Drena como main: aplica (aquí sólo cuenta) y devuelve las peticiones que traían los mensajes, más el desbordamiento.
std::uint64_t drainCounting(MidiInbox& inbox, std::vector<std::pair<MidiMessage, UrgentPanicMarks>>* seen = nullptr)
{
    std::uint64_t marks = 0;
    (void)inbox.drainWithUrgency(
        [&](const MidiMessage& message, const UrgentPanicMarks& m)
        {
            marks += m.count();
            if (seen != nullptr)
                seen->emplace_back(message, m);
        });
    return marks + inbox.takeUrgentOverflow();
}

bool hasPanicOn(const ControlPoll& polled)
{
    return std::any_of(polled.events.begin(), polled.events.end(), [](const ControlEvent& e)
                       { return e.command.kind == ControlActionKind::Panic && e.command.state && !e.command.toggle; });
}
} // namespace

TEST_CASE("ws179 midi: pedal messages request the panic in push before main drains", "[ws179][midi][control]")
{
    auto urgent = std::make_shared<UrgentPanic>();
    MidiInbox inbox(32);
    inbox.setUrgentPanic(urgent);
    const auto triggers = pedalTriggers();
    inbox.setUrgentPanicTriggers(triggers, false);

    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100})); // pulsar el pedal (Note On)
    CHECK(urgent->forced());
    CHECK(urgent->requested() == 1);
    REQUIRE(inbox.push({MidiKind::NoteOff, 1, 40, 0}));        // soltar: va por main
    REQUIRE(inbox.push({MidiKind::Note, 2, 40, 100}));         // otro canal
    REQUIRE(inbox.push({MidiKind::Note, 1, 41, 100}));         // otra nota
    REQUIRE(inbox.push({MidiKind::ControlChange, 5, 64, 30})); // CC por debajo del umbral
    CHECK(urgent->requested() == 1);
    REQUIRE(inbox.push({MidiKind::ControlChange, 5, 64, 127})); // CC omni >= 64
    CHECK(urgent->requested() == 2);
    REQUIRE(inbox.push({MidiKind::ProgramChange, 2, 9, 0})); // PC alterna: con una petición en vuelo, pulsar no activa
    CHECK(urgent->requested() == 2);

    std::vector<std::pair<MidiMessage, UrgentPanicMarks>> seen;
    CHECK(drainCounting(inbox, &seen) == 2);
    REQUIRE(seen.size() == 7);
    CHECK(seen[0].first == MidiMessage{MidiKind::Note, 1, 40, 100}); // el mensaje sigue llegando a main igual
    CHECK(seen[0].second.own);                                       // y marcado: su significado ya es «activar»
    CHECK_FALSE(seen[1].second.own);
    CHECK(seen[5].second.own);
    urgent->acknowledge(2); // main, tras aplicar el pánico activo de esos dos
    CHECK_FALSE(urgent->forced());

    // PC con el pánico apagado: activa; con el pánico ya aplicado por main: pulsar es apagar (va por main).
    REQUIRE(inbox.push({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK(urgent->requested() == 3);
    urgent->acknowledge(drainCounting(inbox));
    urgent->setApplied(true);
    REQUIRE(inbox.push({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK(urgent->requested() == 3);
    urgent->setApplied(false);

    // Con el learn armado el mensaje es para el learn: sin atajo.
    inbox.setUrgentPanicTriggers(triggers, true);
    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(urgent->requested() == 3);
    // Sin disparadores, tampoco.
    inbox.setUrgentPanicTriggers({}, false);
    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(urgent->requested() == 3);
    CHECK(drainCounting(inbox) == 0);
    CHECK_FALSE(urgent->forced());
}

TEST_CASE("ws179 midi: a full inbox drops the pedal message but never its panic request", "[ws179][midi][control]")
{
    // M1: con main ocupado y un flujo de CC la bandeja se llena; el mensaje del pedal se pierde, su petición no.
    auto urgent = std::make_shared<UrgentPanic>();
    MidiInbox inbox(2);
    inbox.setUrgentPanic(urgent);
    const auto triggers = pedalTriggers();
    inbox.setUrgentPanicTriggers(triggers, false);
    while (inbox.push({MidiKind::ControlChange, 1, 7, 1}))
    {
    }
    const auto dropped = inbox.dropped();
    CHECK_FALSE(inbox.push({MidiKind::Note, 1, 40, 100})); // no cabe
    CHECK(inbox.dropped() == dropped + 1);
    CHECK(urgent->requested() == 1);
    CHECK(urgent->forced()); // el audio ya está en pánico y nadie lo confirma sin aplicarlo

    // Sin más mensajes detrás: main la recoge al final de su vuelta (takeUrgentOverflow), la aplica y la confirma.
    std::vector<std::pair<MidiMessage, UrgentPanicMarks>> seen;
    CHECK(drainCounting(inbox, &seen) == 1);
    CHECK(seen.size() == 2);
    urgent->acknowledge(1);
    CHECK_FALSE(urgent->forced());

    // Con mensajes detrás: viaja con el siguiente que entra, en orden (antes que soltar el pedal).
    while (inbox.push({MidiKind::ControlChange, 1, 7, 1}))
    {
    }
    CHECK_FALSE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(urgent->forced());
    std::vector<std::pair<MidiMessage, UrgentPanicMarks>> first;
    (void)inbox.drainWithUrgency([&](const MidiMessage& m, const UrgentPanicMarks& k) { first.emplace_back(m, k); }, 1);
    REQUIRE(inbox.push({MidiKind::NoteOff, 1, 40, 0})); // soltar: ahora sí cabe y lleva la pulsación perdida
    seen.clear();
    CHECK(drainCounting(inbox, &seen) == 1);
    REQUIRE(seen.size() == 2);
    CHECK(seen[1].first.kind == MidiKind::NoteOff);
    CHECK(seen[1].second.earlier == 1);
    CHECK_FALSE(seen[1].second.own);
    urgent->acknowledge(1);
    CHECK_FALSE(urgent->forced());
    CHECK(urgent->acknowledged() == urgent->requested());
}

TEST_CASE("ws179 midi: marks drained with a previous urgent object are acknowledged there", "[ws179][midi][control]")
{
    auto first = std::make_shared<UrgentPanic>();
    auto second = std::make_shared<UrgentPanic>();
    MidiInbox inbox(16);
    inbox.setUrgentPanic(first);
    const auto triggers = pedalTriggers();
    inbox.setUrgentPanicTriggers(triggers, false);
    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(first->forced());
    inbox.setUrgentPanic(second); // otro motor con la misma bandeja (tests)
    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(second->forced());
    CHECK(drainCounting(inbox) == 1);
    CHECK_FALSE(first->forced()); // confirmado en su objeto al drenarlo: ya no hay grafo que lo lea
    second->acknowledge();
    CHECK_FALSE(second->forced());

    // drain() sin marcas no las pierde: pasan a takeUrgentOverflow().
    REQUIRE(inbox.push({MidiKind::Note, 1, 40, 100}));
    CHECK(inbox.drain([](const MidiMessage&) {}) == 1);
    CHECK(second->forced());
    CHECK(inbox.takeUrgentOverflow() == 1);
    second->acknowledge();
    CHECK_FALSE(second->forced());
}

TEST_CASE("ws179 midi: triggers written while the pedal pushes never leave the panic stuck", "[ws179][midi][control]")
{
    // M2: main reescribe los disparadores y el learn sin parar mientras el hilo *midi* empuja; main drena, aplica y
    // confirma. Lo que se lee a medias no usa el atajo; nada queda forzado al final y sólo pisan el pedal las notas
    // 40/41.
    auto urgent = std::make_shared<UrgentPanic>();
    MidiInbox inbox(4096);
    inbox.setUrgentPanic(urgent);
    const std::vector<UrgentPanicTrigger> a{{MidiKind::Note, 1, 40}};
    const std::vector<UrgentPanicTrigger> b{{MidiKind::Note, 1, 41}, {MidiKind::ControlChange, 0, 64}};
    std::atomic<bool> stop{false};
    std::uint64_t pushed = 0;
    std::thread writer(
        [&]
        {
            for (int i = 0; !stop; ++i)
                inbox.setUrgentPanicTriggers(i % 3 == 0 ? std::span<const UrgentPanicTrigger>(a)
                                                        : std::span<const UrgentPanicTrigger>(b),
                                             i % 5 == 0);
        });
    std::thread producer(
        [&]
        {
            for (int i = 0; i < 20000; ++i)
            {
                const auto number = static_cast<std::uint8_t>(40 + i % 3); // 40, 41 y 42 (nunca disparador)
                while (!inbox.push({MidiKind::Note, 1, number, 100}))
                    std::this_thread::yield();
                ++pushed;
            }
        });
    std::uint64_t drained = 0;
    std::uint64_t ownOn42 = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (drained < 20000 && std::chrono::steady_clock::now() < deadline)
        drained += inbox.drainWithUrgency(
            [&](const MidiMessage& m, const UrgentPanicMarks& k)
            {
                if (k.own && m.number == 42)
                    ++ownOn42;
                urgent->acknowledge(k.count()); // main: aplica y confirma
            });
    producer.join();
    stop = true;
    writer.join();
    urgent->acknowledge(inbox.takeUrgentOverflow());
    CHECK(pushed == 20000);
    CHECK(drained == 20000);
    CHECK(ownOn42 == 0);
    CHECK(urgent->requested() > 0); // el atajo funcionó en las lecturas enteras
    CHECK_FALSE(urgent->forced());
    CHECK(urgent->acknowledged() == urgent->requested());
}

TEST_CASE("ws179 midi: the control service publishes panic bindings as pedal triggers", "[ws179][midi][control]")
{
    auto inbox = std::make_shared<MidiInbox>(64);
    ControlService service(inbox);
    auto urgent = std::make_shared<UrgentPanic>();
    service.setUrgentPanic(urgent);

    ControlMap map;
    map.bindings.push_back(panicBinding("note:1:40"));
    map.bindings.push_back(panicBinding("cc:*:64"));
    map.bindings.push_back(panicBinding("pc:2:9"));
    map.bindings.push_back(panicBinding("pc:3:5"));    // un PC con banco del mismo programa le puede ganar en main
    map.bindings.push_back(panicBinding("pc:4:7:b2")); // con banco: el banco lo sigue el router de main
    Binding recall;
    recall.source = *parseMidiSource("pc:3:5:b129");
    recall.action.kind = ControlActionKind::RecallSnapshot;
    recall.action.snapshot = SnapshotId{1};
    map.bindings.push_back(recall);
    Binding bypass;
    bypass.source = *parseMidiSource("note:1:41");
    bypass.action.kind = ControlActionKind::SetBypass;
    bypass.action.plugin = PluginId{1};
    map.bindings.push_back(bypass);
    for (std::uint32_t i = 0; i < map.bindings.size(); ++i)
        map.bindings[i].id = i + 1;
    service.configure(map);

    const auto pushAndCount = [&](const MidiMessage& message)
    {
        const auto before = urgent->requested();
        REQUIRE(inbox->push(message));
        const bool requested = urgent->requested() > before;
        auto polled = service.poll(map, {}, Learn::Clock::now()); // main: drena, "aplica" y confirma
        urgent->acknowledge(polled.urgentPanics);
        CHECK(polled.urgentPanics == (requested ? 1u : 0u));
        CHECK(hasPanicOn(polled) == requested);
        return requested;
    };
    CHECK(pushAndCount({MidiKind::Note, 1, 40, 100}));
    CHECK(pushAndCount({MidiKind::ControlChange, 9, 64, 100}));
    CHECK(pushAndCount({MidiKind::ProgramChange, 2, 9, 0}));
    CHECK_FALSE(pushAndCount({MidiKind::ProgramChange, 3, 5, 0}));
    CHECK_FALSE(pushAndCount({MidiKind::ProgramChange, 4, 7, 0}));
    CHECK_FALSE(pushAndCount({MidiKind::Note, 1, 41, 100})); // bypass, no pánico
    CHECK_FALSE(urgent->forced());

    // Learn armado: sin atajo hasta que caduca o se cancela (lo publica el poll siguiente).
    ControlAction panic;
    panic.kind = ControlActionKind::Panic;
    service.learn().arm(panic, "", Learn::Clock::now());
    (void)service.poll(map, {}, Learn::Clock::now());
    CHECK_FALSE(pushAndCount({MidiKind::Note, 1, 40, 100}));
    service.learn().cancel();
    (void)service.poll(map, {}, Learn::Clock::now());
    CHECK(pushAndCount({MidiKind::Note, 1, 40, 100}));

    // Sin el binding de pánico, sin atajo.
    map.bindings.erase(map.bindings.begin());
    service.configure(map);
    CHECK_FALSE(pushAndCount({MidiKind::Note, 1, 40, 100}));
}

TEST_CASE("ws179 midi: what the pedal already requested is applied as on whatever the map is when main drains",
          "[ws179][midi][control]")
{
    // H2: contado => aplicado. Entre push() (con el binding) y el drenado de main cambia el mapa (otra sesión, un
    // binding quitado), se arma el learn, o el pedal es un PC que alterna: el mensaje marcado se aplica como activar en
    // su sitio y sólo entonces se confirma. Nunca sale del pánico sin un `off` explícito.
    auto inbox = std::make_shared<MidiInbox>(64);
    ControlService service(inbox);
    auto urgent = std::make_shared<UrgentPanic>();
    service.setUrgentPanic(urgent);
    ControlMap withPedal;
    withPedal.bindings.push_back(panicBinding("note:1:40"));
    withPedal.bindings.push_back(panicBinding("pc:2:9"));
    withPedal.bindings[0].id = 1;
    withPedal.bindings[1].id = 2;
    const ControlMap empty;

    SECTION("the new map has no such binding")
    {
        service.configure(withPedal);
        REQUIRE(inbox->push({MidiKind::Note, 1, 40, 100}));
        REQUIRE(urgent->forced());
        service.configure(empty); // main termina de cargar la sesión nueva antes de drenar
        const auto polled = service.poll(empty, {}, Learn::Clock::now());
        CHECK(polled.urgentPanics == 1);
        REQUIRE(polled.events.size() == 1);
        CHECK(hasPanicOn(polled));
        CHECK(polled.events.front().source == ControlEvent::Source::Midi);
    }
    SECTION("the learn is armed between push and drain")
    {
        service.configure(withPedal);
        REQUIRE(inbox->push({MidiKind::Note, 1, 40, 100}));
        ControlAction recall;
        recall.kind = ControlActionKind::RecallSnapshot;
        recall.snapshot = SnapshotId{1};
        service.learn().arm(recall, "", Learn::Clock::now());
        const auto polled = service.poll(withPedal, {}, Learn::Clock::now());
        CHECK(polled.urgentPanics == 1);
        CHECK(hasPanicOn(polled));         // el pánico pedido se aplica igual...
        CHECK(polled.learned.size() == 1); // ...y el learn se queda con la nota
    }
    SECTION("a program change that toggles is applied as on, not as a toggle")
    {
        service.configure(withPedal);
        REQUIRE(inbox->push({MidiKind::ProgramChange, 2, 9, 0}));
        REQUIRE(urgent->forced());
        const auto polled = service.poll(withPedal, {}, Learn::Clock::now());
        CHECK(polled.urgentPanics == 1);
        REQUIRE(polled.events.size() == 1); // sin el `toggle` que daría el router: con el pánico ya puesto, apagaría
        CHECK(hasPanicOn(polled));
    }
    SECTION("a message without a mark still resolves its own panic binding")
    {
        service.configure(withPedal);
        REQUIRE(inbox->push({MidiKind::NoteOff, 1, 40, 0})); // soltar: apagar, por main
        const auto polled = service.poll(withPedal, {}, Learn::Clock::now());
        CHECK(polled.urgentPanics == 0);
        REQUIRE(polled.events.size() == 1);
        CHECK(polled.events.front().command.kind == ControlActionKind::Panic);
        CHECK_FALSE(polled.events.front().command.state);
    }
    urgent->acknowledge(urgent->requested() - urgent->acknowledged()); // main ya "aplicó"
    CHECK_FALSE(urgent->forced());
}
