// WS-123 (parte UI): lógica pura de la mitigación «soltar y recuperar» (OwnerCoupling): qué órdenes sueltan, estados
// soltado/recuperado y qué hace cada evento (orden enviada, respuesta, `pong`, silencio, motor caído y de vuelta). Sin
// JUCE ni ventanas. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/OwnerCouplingLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;
using Action = OwnerCoupling::Action;

namespace
{
OwnerCoupling upCoupling(std::int64_t now = 1000)
{
    OwnerCoupling c;
    REQUIRE(c.engineConnected(true, now) == Action::None); // la primera conexión no reabre nada
    return c;
}
} // namespace

TEST_CASE("ws123 ui logic: las ordenes que sueltan son las que pueden bloquear main", "[ws123][ui][logic]")
{
    for (const char* type : {"plugin.load", "plugin.add", "plugin.copy", "plugin.replace", "session.new",
                             "session.load", "chain.importRfx"})
        CHECK(OwnerCoupling::releasesFor(type));
    for (const char* type : {"plugin.bypass", "plugin.move", "plugin.remove", "param.set", "editor.open", "editor.show",
                             "editor.hide", "editor.close", "snapshot.recall", "session.save", "plugin.thumbnail", ""})
        CHECK_FALSE(OwnerCoupling::releasesFor(type));
}

TEST_CASE("ws123 ui logic: soltar antes de la orden y recuperar con la respuesta", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK_FALSE(c.released());
    CHECK(c.commandSent("plugin.load", 1100) == Action::Release); // preventiva: ya, en el hilo de la UI
    CHECK(c.released());
    CHECK(c.pendingCommands() == 1);
    CHECK(c.commandFinished("plugin.load") == Action::Recover);
    CHECK_FALSE(c.released());
    CHECK(c.pendingCommands() == 0);
}

TEST_CASE("ws123 ui logic: una orden que no bloquea no suelta ni recupera", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.commandSent("plugin.bypass", 1100) == Action::None);
    CHECK_FALSE(c.released());
    CHECK(c.commandFinished("plugin.bypass") == Action::None);
    // La respuesta de una orden que no soltaba no recupera las que sueltan otras
    CHECK(c.commandSent("session.load", 1200) == Action::Release);
    CHECK(c.commandFinished("param.set") == Action::None);
    CHECK(c.released());
    CHECK(c.commandFinished("session.load") == Action::Recover);
}

TEST_CASE("ws123 ui logic: varias ordenes a la vez recuperan con la ultima respuesta", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.commandSent("plugin.load", 1100) == Action::Release);
    CHECK(c.commandSent("plugin.replace", 1110) == Action::None); // ya soltadas
    CHECK(c.pendingCommands() == 2);
    CHECK(c.commandFinished("plugin.load") == Action::None);
    CHECK(c.released());
    CHECK(c.commandFinished("plugin.replace") == Action::Recover);
    // Una respuesta de más (por ejemplo, de otra sesión) no deja el contador en negativo
    CHECK(c.commandFinished("plugin.load") == Action::None);
    CHECK(c.pendingCommands() == 0);
}

TEST_CASE("ws123 ui logic: un error del motor tambien recupera", "[ws123][ui][logic]")
{
    // El aviso de fin es el mismo con respuesta correcta o con error: la ventana no puede quedarse suelta
    auto c = upCoupling();
    CHECK(c.commandSent("plugin.copy", 1100) == Action::Release);
    CHECK(c.commandFinished("plugin.copy") == Action::Recover);
}

TEST_CASE("ws123 ui logic: pong busy suelta y el pong normal siguiente recupera", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.pong(false, 1300) == Action::None);
    CHECK(c.pong(true, 1600) == Action::ReleaseBackground); // reactiva: desde un hilo auxiliar
    CHECK(c.busy());
    CHECK(c.pong(true, 1900) == Action::None); // sigue ocupado: ya está suelto
    CHECK(c.released());
    CHECK(c.pong(false, 2200) == Action::Recover);
    CHECK_FALSE(c.released());
    CHECK_FALSE(c.busy());
}

TEST_CASE("ws123 ui logic: un pong normal no recupera mientras haya una orden en curso", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.commandSent("session.load", 1100) == Action::Release);
    CHECK(c.pong(false, 1200) == Action::None);
    CHECK(c.released());
    CHECK(c.commandFinished("session.load") == Action::Recover);
}

TEST_CASE("ws123 ui logic: sin pong mas alla del limite suelta y el siguiente pong recupera", "[ws123][ui][logic]")
{
    auto c = upCoupling(1000);
    // El límite deja el margen de 300 ms sobre el ping de 333 ms: un pong por intervalo nunca lo supera
    CHECK(c.silenceLimitMs() == 333 + kPongSilenceSlackMs);
    CHECK(c.tick(1000 + 333) == Action::None);
    CHECK(c.pong(false, 1000 + 333) == Action::None);
    CHECK(c.tick(1333 + 600) == Action::None);
    CHECK_FALSE(c.silent());
    CHECK(c.tick(1333 + 700) == Action::ReleaseBackground);
    CHECK(c.silent());
    CHECK(c.released());
    CHECK(c.tick(1333 + 900) == Action::None);
    CHECK(c.pong(false, 1333 + 950) == Action::Recover);
    CHECK_FALSE(c.silent());
    CHECK_FALSE(c.released());
}

TEST_CASE("ws123 ui logic: una orden sin respuesta caduca con el latido normal", "[ws123][ui][logic]")
{
    auto c = upCoupling(1000);
    CHECK(c.commandSent("plugin.load", 1000) == Action::Release);
    // La respuesta se perdió pero el motor contesta: pasado el tope, las ventanas vuelven
    std::int64_t now = 1000;
    Action last = Action::None;
    while (now < 1000 + kReleasePendingMaxMs + 1000 && last == Action::None)
    {
        now += 300;
        c.pong(false, now);
        last = c.tick(now);
    }
    CHECK(last == Action::Recover);
    CHECK(now > 1000 + kReleasePendingMaxMs);
    CHECK(c.pendingCommands() == 0);
}

TEST_CASE("ws123 ui logic: con el motor caido no se suelta nada", "[ws123][ui][logic]")
{
    OwnerCoupling c; // nunca estuvo conectado
    CHECK(c.commandSent("plugin.load", 100) == Action::None);
    CHECK_FALSE(c.released());
    CHECK(c.pong(true, 200) == Action::None);
    CHECK(c.tick(100000) == Action::None);
    CHECK_FALSE(c.released());

    auto up = upCoupling();
    CHECK(up.engineConnected(false, 2000) == Action::None);
    CHECK_FALSE(up.engineUp());
    CHECK(up.commandSent("session.load", 2100) == Action::None);
    CHECK(up.pong(true, 2200) == Action::None);
    CHECK(up.tick(9000) == Action::None); // el silencio no cuenta sin motor
    CHECK_FALSE(up.released());
    CHECK(up.pendingCommands() == 0);
}

TEST_CASE("ws123 ui logic: si el motor cae estando suelto no hay nada que recuperar", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.commandSent("session.load", 1100) == Action::Release);
    CHECK(c.engineConnected(false, 1200) == Action::None); // el SO ya liberó las ventanas
    CHECK_FALSE(c.released());
    CHECK(c.pendingCommands() == 0);
}

TEST_CASE("ws123 ui logic: al reconectar tras una caida se reabren con dueno", "[ws123][ui][logic]")
{
    auto c = upCoupling();
    CHECK(c.engineConnected(false, 2000) == Action::None);
    CHECK(c.engineConnected(true, 4000) == Action::ReopenAll);
    CHECK(c.engineUp());
    CHECK_FALSE(c.released());
    // Repetir el mismo estado no repite la acción
    CHECK(c.engineConnected(true, 4100) == Action::None);
    // Y el latido vuelve a contar desde la reconexión, no desde antes de la caída
    CHECK(c.tick(4100 + 300) == Action::None);
    CHECK(c.tick(4000 + 700) == Action::ReleaseBackground);
}
