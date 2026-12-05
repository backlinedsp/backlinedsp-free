// Tests de WS-249 (a), CA-a5 con coste acotado: LiveDirtyWatch (qué plugin se mira, cuándo y contra qué referencia)
// con un reloj y unos estados de prueba, sin motor ni plugins; y las dos funciones nuevas de AudioHost que usa el motor
// (probeState y openEditors) con el TestPlugin y audio simulado. El de openEditors con una carátula de verdad abre una
// ventana en la pantalla virtual del host de editores (fuera del escritorio real) y pasa por la guarda de ventanas.
// Nombres de TEST_CASE en ASCII.

#include "Ws056Support.h"

#include "engine/LiveDirtyWatch.h"

#if defined(_WIN32)
#include "../plugins/clap/WindowTestGate.h"

#include <juce_gui_basics/juce_gui_basics.h>
#endif

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace std::chrono_literals;
using engine_detail::LiveDirtyTiming;
using engine_detail::LiveDirtyWatch;

namespace
{
/// Reloj y plugins de prueba: el estado de cada plugin es un texto; `cost` es lo que «tarda» su getState (el reloj
/// avanza eso dentro de la llamada).
struct FakePlugins
{
    LiveDirtyWatch::Clock::time_point now = LiveDirtyWatch::Clock::time_point{} + 1h;
    std::map<std::uint32_t, std::string> state;
    std::map<std::uint32_t, std::chrono::milliseconds> cost;
    std::vector<std::uint32_t> probed; ///< a quién se le pidió el estado, en orden
    bool failing = false;

    std::function<LiveDirtyWatch::Clock::time_point()> clock()
    {
        return [this] { return now; };
    }

    LiveDirtyWatch::Probe probe()
    {
        return [this](PluginId id) -> std::optional<PluginState>
        {
            probed.push_back(id.value);
            now += cost[id.value];
            if (failing || !state.contains(id.value))
                return std::nullopt;
            PluginState s;
            s.codec = "test";
            for (const char c : state[id.value])
                s.data.push_back(static_cast<std::byte>(c));
            return s;
        };
    }

    static PluginState blob(const std::string& text)
    {
        PluginState s;
        s.codec = "test";
        for (const char c : text)
            s.data.push_back(static_cast<std::byte>(c));
        return s;
    }
};

/// Avanza el reloj `step` y hace una vuelta de pump() (una pasada como mucho), `count` veces; devuelve las pasadas.
std::vector<LiveDirtyPass> run(LiveDirtyWatch& watch, FakePlugins& fake, int count,
                               std::chrono::milliseconds step = 100ms)
{
    std::vector<LiveDirtyPass> passes;
    for (int i = 0; i < count; ++i)
    {
        fake.now += step;
        if (auto pass = watch.pump(fake.probe()))
            passes.push_back(*pass);
    }
    return passes;
}

bool anyDirty(const std::vector<LiveDirtyPass>& passes)
{
    return std::any_of(passes.begin(), passes.end(), [](const LiveDirtyPass& p) { return p.armed && p.changed; });
}
} // namespace

TEST_CASE("ws249a watch: an editor is sampled after the settle delay and armed on two equal samples", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "A";
    const std::vector<PluginId> open{PluginId{1}};
    watch.setOpenEditors(open);
    CHECK(watch.watched() == 1);

    CHECK(run(watch, fake, 9).empty()); // 0,9 s: aún no toca la primera muestra
    auto passes = run(watch, fake, 2);  // 1,0-1,1 s: primera muestra
    REQUIRE(passes.size() == 1);
    CHECK_FALSE(passes[0].armed);
    CHECK_FALSE(passes[0].armedNow);
    CHECK_FALSE(watch.armed(PluginId{1}));
    passes = run(watch, fake, 10); // 1 s después: igual, fija la referencia
    REQUIRE(passes.size() == 1);
    CHECK(passes[0].armedNow);
    CHECK(watch.armed(PluginId{1}));

    passes = run(watch, fake, 10); // sin cambios: compara y no hay diferencia
    REQUIRE(passes.size() == 1);
    CHECK(passes[0].armed);
    CHECK_FALSE(passes[0].changed);

    fake.state[1] = "B"; // cambio hecho sólo en la carátula
    passes = run(watch, fake, 10);
    REQUIRE(passes.size() == 1);
    CHECK(passes[0].armed);
    CHECK(passes[0].changed);
    CHECK(passes[0].bytes == 1);
}

TEST_CASE("ws249a watch: a plugin that changes its state when its editor opens does not count as a change",
          "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "guardado";
    const std::vector<PluginId> open{PluginId{1}};
    watch.setOpenEditors(open);
    fake.state[1] = "abierta: pestana 2";                   // al abrir
    auto passes = run(watch, fake, 12);                     // primera muestra
    fake.state[1] = "abierta: pestana 2, analizador listo"; // y otra vez un poco después
    auto more = run(watch, fake, 40);                       // 4 s más sin tocar nada
    passes.insert(passes.end(), more.begin(), more.end());
    CHECK_FALSE(anyDirty(passes));
    CHECK(std::any_of(passes.begin(), passes.end(), [](const LiveDirtyPass& p) { return !p.armed && p.changed; }));
    CHECK(watch.armed(PluginId{1}));

    fake.state[1] = "preset elegido"; // y después, un cambio de verdad sí cuenta
    CHECK(anyDirty(run(watch, fake, 12)));
}

TEST_CASE("ws249a watch: one pass per pump, the most overdue first, only editors that are open", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    for (std::uint32_t id = 1; id <= 3; ++id)
        fake.state[id] = "s" + std::to_string(id);
    const std::vector<PluginId> two{PluginId{1}, PluginId{2}};
    watch.setOpenEditors(two);
    fake.now += 5s; // las dos atrasadas a la vez
    CHECK(watch.pump(fake.probe()).has_value());
    CHECK(fake.probed.size() == 1);
    CHECK(watch.pump(fake.probe()).has_value());
    CHECK(fake.probed.size() == 2);
    CHECK_FALSE(watch.pump(fake.probe()).has_value()); // ninguna más hasta su intervalo
    CHECK(fake.probed == std::vector<std::uint32_t>{1, 2});

    const std::vector<PluginId> onlyThree{PluginId{3}}; // se cierran 1 y 2, se abre 3
    watch.setOpenEditors(onlyThree);
    CHECK(watch.watched() == 1);
    fake.probed.clear();
    run(watch, fake, 60);
    CHECK_FALSE(fake.probed.empty());
    CHECK(std::all_of(fake.probed.begin(), fake.probed.end(), [](std::uint32_t id) { return id == 3; }));

    watch.setOpenEditors({}); // ninguna abierta: nada que mirar
    fake.probed.clear();
    CHECK(run(watch, fake, 60).empty());
    CHECK(fake.probed.empty());
}

TEST_CASE("ws249a watch: a slow getState spaces out the passes of that plugin", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "rapido";
    fake.state[2] = "lento";
    fake.state[3] = "lentisimo";
    fake.cost[1] = 2ms;   // x100 = 0,2 s -> el mínimo, 1 s
    fake.cost[2] = 30ms;  // x100 = 3 s
    fake.cost[3] = 600ms; // x100 = 60 s -> el tope, 30 s
    const std::vector<PluginId> open{PluginId{1}, PluginId{2}, PluginId{3}};
    watch.setOpenEditors(open);
    std::map<std::uint32_t, std::int64_t> next;
    for (const auto& pass : run(watch, fake, 30))
        next[pass.plugin.value] = pass.nextInMs;
    CHECK(next[1] == 1000);
    CHECK(next[2] == 3000);
    CHECK(next[3] == 30000);

    // En 60 s: el rápido unas 60 veces, el lento unas 20, el lentísimo 2 o 3; la pasada más larga es la del lentísimo
    // (no se puede partir un getState). Main dedica a esto ~0,2 % (rápido) + ~1 % (lento) + ~2 % (lentísimo: con el
    // tope de 30 s, 600 ms cada 30 s).
    fake.probed.clear();
    double busyMs = 0.0;
    double longest = 0.0;
    for (const auto& pass : run(watch, fake, 600))
    {
        busyMs += pass.ms;
        longest = std::max(longest, pass.ms);
    }
    const auto count = [&](std::uint32_t id) { return std::count(fake.probed.begin(), fake.probed.end(), id); };
    CHECK(count(1) >= 50);
    CHECK(count(2) >= 15);
    CHECK(count(2) <= 25);
    CHECK(count(3) <= 3);
    CHECK(longest == 600.0);
    const double elapsedMs = 600 * 100.0 + busyMs;
    CHECK(busyMs / elapsedMs < 0.04);
}

TEST_CASE("ws249a watch: a plugin that does not deliver its state never counts as a change", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "A";
    const std::vector<PluginId> open{PluginId{1}};
    watch.setOpenEditors(open);
    run(watch, fake, 25);
    REQUIRE(watch.armed(PluginId{1}));
    fake.failing = true;
    const auto passes = run(watch, fake, 30);
    REQUIRE_FALSE(passes.empty());
    CHECK(std::all_of(passes.begin(), passes.end(), [](const LiveDirtyPass& p) { return p.failed && !p.changed; }));
    fake.failing = false; // vuelve a entregar lo mismo: sigue sin cambios
    CHECK_FALSE(anyDirty(run(watch, fake, 12)));
}

TEST_CASE("ws249a watch: after saving the reference is what was saved", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "A";
    fake.state[2] = "X";
    const std::vector<PluginId> open{PluginId{1}, PluginId{2}};
    watch.setOpenEditors(open);
    run(watch, fake, 30);
    REQUIRE(watch.armed(PluginId{1}));
    REQUIRE(watch.armed(PluginId{2}));

    fake.state[1] = "B"; // cambio en la carátula de 1 -> dirty
    CHECK(anyDirty(run(watch, fake, 12)));
    // Guardar: lo guardado de 1 es "B"; el getState de 2 falló al guardar (sin estado fiable)
    const auto saved = FakePlugins::blob("B");
    watch.rearm([&](PluginId id) -> const PluginState* { return id == PluginId{1} ? &saved : nullptr; });
    CHECK(watch.armed(PluginId{1}));
    CHECK_FALSE(watch.armed(PluginId{2}));       // vuelve a esperar a que se estabilice
    CHECK_FALSE(anyDirty(run(watch, fake, 40))); // "B" ya no es un cambio
    CHECK(watch.armed(PluginId{2}));
    fake.state[1] = "C";
    CHECK(anyDirty(run(watch, fake, 12)));
}

TEST_CASE("ws249a watch: after a cue every editor waits for its state to settle again", "[ws249a][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "A";
    const std::vector<PluginId> open{PluginId{1}};
    watch.setOpenEditors(open);
    run(watch, fake, 25);
    REQUIRE(watch.armed(PluginId{1}));
    watch.resettle();
    CHECK_FALSE(watch.armed(PluginId{1}));
    fake.state[1] = "cue 2"; // los parámetros del cue llegan al plugin
    CHECK_FALSE(anyDirty(run(watch, fake, 30)));
    CHECK(watch.armed(PluginId{1}));
    watch.clear(); // sesión sustituida
    CHECK(watch.watched() == 0);
}

// --- WS-254: con la sesión ya modificada la comprobación sigue; cada cambio se cuenta UNA vez -----------------------

TEST_CASE("ws254 watch: each change made in the editor is reported once and the reference follows it", "[ws254][watch]")
{
    FakePlugins fake;
    LiveDirtyWatch watch({}, fake.clock());
    fake.state[1] = "A";
    const std::vector<PluginId> open{PluginId{1}};
    watch.setOpenEditors(open);
    run(watch, fake, 25);
    REQUIRE(watch.armed(PluginId{1}));

    const auto changes = [](const std::vector<LiveDirtyPass>& passes)
    {
        return std::count_if(passes.begin(), passes.end(), [](const LiveDirtyPass& p) { return p.armed && p.changed; });
    };

    fake.state[1] = "B";                // primer cambio: la sesión pasa a modificada y el plugin va al autoguardado
    auto passes = run(watch, fake, 50); // 5 s: ~5 pasadas
    CHECK(passes.size() >= 4);
    CHECK(changes(passes) == 1); // una sola vez, no en cada pasada (antes la referencia se quedaba en "A")
    CHECK(watch.armed(PluginId{1}));

    fake.state[1] = "C"; // con la sesión ya modificada: otro cambio, otra vez una sola
    CHECK(changes(run(watch, fake, 50)) == 1);
    fake.state[1] = "A"; // volver a lo de antes también es un cambio (lo último que vio era "C")
    CHECK(changes(run(watch, fake, 50)) == 1);
    CHECK(changes(run(watch, fake, 50)) == 0); // y nada más sin tocar

    // Guardar fija la referencia en lo guardado, como antes.
    const auto saved = FakePlugins::blob("A");
    watch.rearm([&](PluginId) -> const PluginState* { return &saved; });
    CHECK(changes(run(watch, fake, 30)) == 0);
    fake.state[1] = "D";
    CHECK(changes(run(watch, fake, 30)) == 1);
}

// --- AudioHost: probeState y openEditors -----------------------------------------------------------------------------

TEST_CASE("ws249a host: probeState returns the live state without touching the session or warning", "[ws249a][host]")
{
    ws056::HostRig rig;
    rig.session.channels = {ws056::channel(1, {1}, {1}, {1})};
    rig.session.plugins = {ws056::pluginModel(1, ws056::testPluginRef())};
    rig.session.nextId = {2, 2, 1, 1};
    REQUIRE(rig.start());
    REQUIRE(rig.host->instanceStatus(PluginId{1}) == InstanceStatus::Ready);
    const auto stored = [&] { return rig.session.plugins[0].state; };
    const auto before = stored();

    auto* plugin = rig.testFormat->lastCreated;
    REQUIRE(plugin != nullptr);
    plugin->notes = "preset elegido en la caratula";
    const auto live = rig.host->probeState(PluginId{1});
    REQUIRE(live.has_value());
    CHECK_FALSE(live->data.empty());
    CHECK(stored().has_value() == before.has_value()); // la sesión no cambia
    if (before && stored())
        CHECK(stored()->data == before->data);
    const auto again = rig.host->probeState(PluginId{1});
    REQUIRE(again.has_value());
    CHECK(again->data == live->data); // mismo estado, mismos bytes

    CHECK_FALSE(rig.host->probeState(PluginId{9}).has_value()); // no existe
    test::TestPlugin::setStateFailure(true);
    CHECK_FALSE(rig.host->probeState(PluginId{1}).has_value()); // no lo entrega
    test::TestPlugin::setStateFailure(false);
    rig.pump();
    CHECK_FALSE(rig.hasNotice("plugin.noState")); // sin avisos: es una consulta
    CHECK(rig.host->openEditors().empty());       // sin carátulas
}

#if defined(_WIN32)
namespace
{
/// Una pantalla virtual a la derecha de todas las reales (píxeles lógicos de JUCE): las carátulas nunca tocan el
/// escritorio real.
std::vector<EditorDisplay> virtualDisplays249()
{
    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds(false);
    const int base = total.getRight() + 600;
    std::vector<EditorDisplay> displays(1);
    displays[0] = {base, 100, 2400, 1600, base, 100, 2400, 1560, 1.0, true};
    return displays;
}
} // namespace

TEST_CASE("ws249a host: openEditors lists the plugins whose editor is open", "[ws249a][host][window]")
{
    ws056::RigOptions options;
    options.testPlugin.editorWidth = 320;
    options.testPlugin.editorHeight = 200;
    options.displayProvider = virtualDisplays249;
    ws056::HostRig rig(options);
    rig.session.channels = {ws056::channel(1, {1}, {1}, {1, 2})};
    rig.session.plugins = {ws056::pluginModel(1, ws056::testPluginRef()),
                           ws056::pluginModel(2, ws056::testPluginRef())};
    rig.session.nextId = {2, 3, 1, 1};
    REQUIRE(rig.start());
    CHECK(rig.host->openEditors().empty());
    if (const auto blocker = test::windowTestBlocker(); !blocker.empty())
        SKIP("ventana de prueba no abierta: " << blocker);
    WS_NO_FOREGROUND_STEAL(); // WS-125
    const auto display = virtualDisplays249().front();
    EditorPlacement placement;
    placement.x = display.userX + 40;
    placement.y = display.userY + 40;
    placement.display = 0;
    placement.fullscreen = false;
    placement.frame = EditorFrame::Native;
    REQUIRE(rig.host->editorCommand(EditorOpen{PluginId{2}, placement, EditorFocus{false, 0}}, rig.session).ok());
    rig.juce.runFor(200);
    rig.pump();
    CHECK(rig.host->openEditors() == std::vector<PluginId>{PluginId{2}});
    REQUIRE(rig.host->editorCommand(EditorClose{PluginId{2}}, rig.session).ok());
    rig.juce.runFor(100);
    rig.pump();
    CHECK(rig.host->openEditors().empty());
}
#endif
