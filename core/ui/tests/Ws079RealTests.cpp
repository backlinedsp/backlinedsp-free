// WS-079: la pantalla de plugin v2 contra el motor real en proceso (audio simulado, plugin de prueba con cuatro
// parámetros): A/B manda los param.set en bloque y el motor los aplica; "Escuchar sin plugin" pone y quita el bypass
// real. Sin ventanas (el editor no se abre), sin dispositivos reales y sin entrada simulada. Nombres de TEST_CASE sólo
// ASCII (ctest en Windows).

#include "Ws032bSupport.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
float valueOf(EditorRig& rig, PluginId id, const std::string& name)
{
    for (const auto& p : rig.source.pluginDetail(id).params)
        if (p.name == name)
            return p.value;
    return -1.0f;
}

bool bypassOf(EditorRig& rig, PluginId id)
{
    for (const auto& c : rig.source.state().channels)
        for (const auto& s : c.slots)
            if (s.id == id)
                return s.bypass;
    return false;
}

/// WS-220 (b): el motor publica `plugins.<id>.listenBypass` (escucha momentánea; el bypass guardado no cambia).
bool listenOf(EditorRig& rig, PluginId id)
{
    for (const auto& c : rig.source.state().channels)
        for (const auto& s : c.slots)
            if (s.id == id)
                return s.listenBypass;
    return false;
}

/// Mueve un parámetro como lo haría un arrastre en la pantalla (gesto completo por la fuente real).
void drag(EditorRig& rig, PluginScreen& screen, const std::string& name, float value)
{
    ParamControl* control = nullptr;
    for (int i = 0; i < screen.paramList().controlCount(); ++i)
        if (screen.paramList().control(i)->row().param.name == name)
            control = screen.paramList().control(i);
    REQUIRE(control != nullptr);
    control->beginGesture();
    control->dragTo(value);
    control->endGesture();
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, screen.plugin(), name) - value) < 0.01f; }));
}
} // namespace

TEST_CASE("ws079 real: A/B envia los param.set en bloque y el motor real los aplica", "[ws079][real][ab]")
{
    ProbeExtraParams extra;
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).params.size() >= 4; }));
    auto& screen = rig.makeScreen(id);
    REQUIRE(rig.waitFor([&] { return screen.paramList().controlCount() >= 4; }));

    drag(rig, screen, "Gain", 0.9f);
    drag(rig, screen, "Mix", 0.1f);
    REQUIRE(screen.switchAb(AbSlot::B)); // B nace como copia del estado vivo
    CHECK(screen.abDifferences() == 0);
    drag(rig, screen, "Gain", 0.2f);
    drag(rig, screen, "Mix", 0.8f);
    CHECK(screen.abDifferences() == 2);

    REQUIRE(screen.switchAb(AbSlot::A));
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, id, "Gain") - 0.9f) < 0.01f; }));
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, id, "Mix") - 0.1f) < 0.01f; }));
    CHECK(screen.abActive() == AbSlot::A);
    REQUIRE(rig.waitFor([&] { return screen.abDifferences() == 2; }));

    REQUIRE(screen.switchAb(AbSlot::B));
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, id, "Gain") - 0.2f) < 0.01f; }));
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, id, "Mix") - 0.8f) < 0.01f; }));

    // Copiar A->B con B activo: el vivo vuelve a ser A
    REQUIRE(screen.copyAToB());
    REQUIRE(rig.waitFor([&] { return std::abs(valueOf(rig, id, "Gain") - 0.9f) < 0.01f; }));
    REQUIRE(rig.waitFor([&] { return screen.abDifferences() == 0; }));
}

TEST_CASE("ws079 real: escuchar sin plugin pone el bypass en el motor mientras se mantiene y lo quita al soltar",
          "[ws079][real][listen]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id);
    REQUIRE_FALSE(bypassOf(rig, id));

    REQUIRE(screen.listenPress());
    REQUIRE(rig.waitFor([&] { return listenOf(rig, id); })); // WS-220 (b): orden momentánea, no `plugin.bypass`
    CHECK(screen.listening());
    CHECK_FALSE(bypassOf(rig, id)); // la sesión no cambia
    CHECK_FALSE(screen.state().bypass);
    CHECK(screen.state().listenBypass);

    screen.listenRelease();
    REQUIRE(rig.waitFor([&] { return !listenOf(rig, id); }));
    CHECK_FALSE(bypassOf(rig, id));
    CHECK_FALSE(screen.listening());

    // Con el bypass ya puesto por el usuario no se toca nada, ni al pulsar ni al soltar
    screen.toggleBypass();
    REQUIRE(rig.waitFor([&] { return bypassOf(rig, id); }));
    CHECK_FALSE(screen.listenPress());
    screen.listenRelease();
    rig.settle();
    CHECK(bypassOf(rig, id));
    CHECK_FALSE(listenOf(rig, id));
}
