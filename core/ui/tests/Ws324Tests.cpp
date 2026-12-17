// WS-324: una petición de salida del sistema (⌘Q, cierre de sesión) pasa por el flujo de cierre de Archivo > Salir.
// Se prueba `SystemQuit` con la shell y `CloseFlow` reales sobre el motor simulado, tal como las
// monta `AppRoot`. Ni ventanas reales, ni dispositivos de audio, ni entrada simulada. Nombres de caso sólo ASCII.

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CloseFlow.h"
#include "backlinedsp/ui/SystemQuit.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/RackLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <functional>
#include <optional>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> makeMock()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(MockEngine::loadFile(fs::path(BACKLINEDSP_TEST_FIXTURES_DIR) / "session-v1-example.backline",
                                 MockScenario::Demo, kReferenceLimits, engine, error));
    return engine;
}

AppShellOptions staticOptions()
{
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    return options;
}

/// Lo que `AppRoot` monta alrededor de la shell: `CloseFlow` cuya salida (`quit_`) llama a la salida final que recibió
/// (`SystemQuit::finalQuit()`, el mismo tipo y la misma llamada que usan los Main de Free y Pro) y el reenvío de las
/// acciones del panel. `requestClose()` es el de `AppRoot`: pasa por `AppShell::requestClose()`.
struct RootStandIn
{
    RootStandIn(IRackSource& source, AppShell& shellRef, const SystemQuit& quit)
        : shell(shellRef), final_(quit.finalQuit())
    {
        flow = std::make_unique<CloseFlow>(
            source, shellRef,
            [this](bool save)
            {
                savedOnExit = save;
                if (final_)
                    final_();
            },
            "");
        shell.onCloseAction = [this](CloseAction action) { flow->handle(action); };
    }

    void requestClose()
    {
        shell.requestClose();
    }

    AppShell& shell;
    std::function<void()> final_;
    std::unique_ptr<CloseFlow> flow;
    std::optional<bool> savedOnExit;
};

/// Cuenta las salidas finales (`JUCEApplication::quit()` en la app real). `SystemQuit::finalQuit()` es exactamente
/// `quitNow`: nunca llama a `requested()`, de modo que la salida del flujo no puede volver a entrar por la petición.
struct Quits
{
    int count = 0;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws324 system quit with unsaved changes shows the close flow and does not quit",
                 "[ws324][close]")
{
    auto mock = makeMock();
    mock->setSessionInfo(true, "C:/sesiones/bar.backline", false); // el motor publica la sesión con cambios sin guardar
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);

    REQUIRE(shell.closePanelVisible()); // se muestra el flujo de cierre
    CHECK(quits.count == 0);            // y NO se cierra hasta resolverlo
    REQUIRE(shell.closeButton(2) != nullptr);
    CHECK(shell.closeButton(0)->text() == "Guardar y salir");
    CHECK(shell.closeButton(1)->text() == "Salir sin guardar");
    CHECK(shell.closeButton(2)->text() == "Cancelar");

    // «Cancelar»: la aplicación sigue abierta.
    shell.closeButton(2)->onClick();
    CHECK_FALSE(shell.closePanelVisible());
    CHECK(quits.count == 0);

    // De nuevo la petición del sistema; el usuario elige «Salir sin guardar»: la salida final se llama exactamente una
    // vez, sin guardar.
    systemQuit.requested(&root);
    REQUIRE(shell.closePanelVisible());
    shell.closeButton(1)->onClick();
    CHECK(quits.count == 1);
    REQUIRE(root.savedOnExit.has_value());
    CHECK_FALSE(*root.savedOnExit);
}

TEST_CASE_METHOD(JuceFixture, "ws324 a second system request with the panel open neither duplicates it nor quits",
                 "[ws324][close]")
{
    auto mock = makeMock();
    mock->setSessionInfo(true, "C:/sesiones/bar.backline", false);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);
    REQUIRE(shell.closePanelVisible());
    const auto title = shell.closeView().title;
    const auto buttons = shell.closeView().choices.size();

    systemQuit.requested(&root); // otro ⌘Q, otro intento de apagado
    systemQuit.requested(&root);

    CHECK(shell.closePanelVisible());
    CHECK(shell.closeView().title == title); // el mismo panel, no uno apilado
    CHECK(shell.closeView().choices.size() == buttons);
    CHECK(quits.count == 0);

    shell.closeButton(2)->onClick(); // Cancelar: un solo panel que cerrar
    CHECK_FALSE(shell.closePanelVisible());
    CHECK(quits.count == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws324 save and quit started by a system request saves and then quits once",
                 "[ws324][close]")
{
    auto mock = makeMock();
    mock->setSessionInfo(true, "C:/sesiones/bar.backline", false);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);
    REQUIRE(shell.closePanelVisible());
    const auto savesBefore = mock->saveCount();
    shell.closeButton(0)->onClick(); // Guardar y salir
    CHECK(mock->saveCount() == savesBefore + 1);
    CHECK(root.flow->saving());
    CHECK(quits.count == 0); // todavía no: falta la respuesta del motor

    CommandOutcome saved;
    saved.type = "session.save";
    saved.result = CommandResult::Ok;
    CHECK(root.flow->handleOutcome(saved));
    CHECK(quits.count == 1);
    REQUIRE(root.savedOnExit.has_value());
    CHECK(*root.savedOnExit);
}

TEST_CASE_METHOD(JuceFixture, "ws324 save and quit started by a system request does not quit if the save fails",
                 "[ws324][close]")
{
    auto mock = makeMock();
    mock->setSessionInfo(true, "C:/sesiones/bar.backline", false);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);
    shell.closeButton(0)->onClick(); // Guardar y salir
    REQUIRE(root.flow->saving());

    CommandOutcome failed;
    failed.type = "session.save";
    failed.result = CommandResult::Invalid;
    failed.errorCode = "session.io";
    failed.message = "No se pudo guardar la sesion: disco lleno";
    CHECK(root.flow->handleOutcome(failed));

    CHECK(quits.count == 0); // sin guardar no se sale
    CHECK_FALSE(root.flow->saving());
    REQUIRE(shell.closePanelVisible()); // el panel vuelve con el motivo y las opciones
    CHECK(shell.closeButton(0)->text() == "Reintentar");
}

TEST_CASE_METHOD(JuceFixture, "ws324 system quit in SHOW mode asks even without changes", "[ws324][close]")
{
    auto mock = makeMock();
    REQUIRE(mock->setShowMode(true) == CommandResult::Ok);
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);

    REQUIRE(shell.closePanelVisible());
    CHECK(shell.closeView().title == "Modo SHOW activo");
    CHECK(quits.count == 0);
}

TEST_CASE_METHOD(JuceFixture, "ws324 system quit without changes quits at once", "[ws324][close]")
{
    auto mock = makeMock();
    AppShell shell(*mock, staticOptions());
    shell.setSize(1280, 760);
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });
    RootStandIn root(*mock, shell, systemQuit);

    systemQuit.requested(&root);

    CHECK_FALSE(shell.closePanelVisible()); // sin aviso
    CHECK(quits.count == 1);                // cierra por la salida final de la interfaz
}

TEST_CASE("ws324 system quit without a user interface or with it already destroyed quits directly", "[ws324][close]")
{
    Quits quits;
    const SystemQuit systemQuit([&] { ++quits.count; });

    // Roles de motor, escáner, demos: nunca hubo interfaz.
    systemQuit.requested(static_cast<RootStandIn*>(nullptr));
    CHECK(quits.count == 1);

    // Apagado con la interfaz ya destruida (`root.reset()` en shutdown): no se desreferencia nada y cierra.
    struct Dummy
    {
        void requestClose()
        {
        }
    };
    std::unique_ptr<Dummy> gone = std::make_unique<Dummy>();
    gone.reset();
    systemQuit.requested(gone.get());
    CHECK(quits.count == 2);

    // Sin salida directa no pasa nada.
    const SystemQuit nothing({});
    nothing.requested(static_cast<RootStandIn*>(nullptr));
    CHECK(quits.count == 2);
}
