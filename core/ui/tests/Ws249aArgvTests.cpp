// WS-249 (a): una ruta de sesion con tildes sobrevive a los tres pasos de `--session`: los argumentos que arma la
// interfaz para el motor, la lectura de esos argumentos en el motor y la linea de ordenes de la propia interfaz. Todo
// es UTF-8 (juce::String lo lee asi): ningun paso pasa por la pagina ANSI de Windows. Sin procesos, ventanas ni motor.
// Nombres de TEST_CASE en ASCII.

#include "backlinedsp/engine/Engine.h"
#include "backlinedsp/ui/AppRoot.h"
#include "backlinedsp/ui/EngineProcess.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_core/juce_core.h>

#include <filesystem>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

TEST_CASE("ws249a utf8: a --session path with accents survives the app command line and the engine arguments",
          "[ws249a][utf8]")
{
    // La ruta sale de la interfaz como argumento UTF-8, el motor la lee como UTF-8 y la interfaz de la linea de ordenes
    // (juce::String) tambien: ninguno de los tres pasos pasa por la pagina ANSI de Windows.
    const std::filesystem::path accented = std::filesystem::path(u8"C:/Sesiones/Mañana en la Raúta.backline");

    // 1) la interfaz arma el argumento del motor
    const auto args = engineLaunchArguments(accented, false, 1);
    REQUIRE(args.size() == 4);
    const auto u8 = accented.generic_u8string();
    CHECK(args[3] == "--session=" + std::string(reinterpret_cast<const char*>(u8.data()), u8.size()));

    // 2) el motor la entiende (con `=` y con espacio)
    const auto launch = parseEngineLaunch(args);
    REQUIRE(launch.has_value());
    CHECK(launch->sessionFile == accented);
    const std::vector<std::string> spaced{"--headless", "--session", args[3].substr(10)};
    const auto launchSpaced = parseEngineLaunch(spaced);
    REQUIRE(launchSpaced.has_value());
    CHECK(launchSpaced->sessionFile == accented);

    // 3) la interfaz la lee de su linea de ordenes (`--session=` de la aplicacion; la ruta lleva espacios, asi que va
    //    entre comillas, como la entrega Windows)
    const auto quoted = "--session=\"" + args[3].substr(10) + "\"";
    const auto options = appRootOptionsFromCommandLine(juce::String(juce::CharPointer_UTF8(quoted.c_str())),
                                                       "BacklineDSP Free", "0.1.0");
    CHECK(options.sessionFile == accented);
}
