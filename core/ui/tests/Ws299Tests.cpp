// WS-299 (h1): los textos de la barra de menús, la barra superior y las pestañas de modo salen del catálogo
// `app.shell.*` y `app.topbar.*`. Lógica pura (sin JUCE): cada clave que usa el código existe en `es`, el español no
// cambia y con `qps-ploc` los textos salen entre ⟦ ⟧ (también los de la zona que el comparador de capturas no vigila:
// el contador de cortes). Cada test fija el idioma él mismo y el listener de Catch2 lo restaura a `es`. Nombres de
// TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/CutsModel.h"
#include "backlinedsp/ui/rack/IndicatorLogic.h"
#include "backlinedsp/ui/rack/ModeNav.h"

#include <catch2/catch_test_macros.hpp>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = backlinedsp::i18n;
using namespace backlinedsp::ui;

namespace
{
// Los archivos de WS-299 (relativos a la raíz del repositorio).
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/AppMenu.cpp",
    "core/ui/src/AppRoot.cpp",
    "core/ui/src/AppShell.cpp",
    "core/ui/src/RackBars.cpp",
    "core/ui/include/backlinedsp/ui/RackBars.h",
    "core/ui/src/CutsCounter.cpp",
    "core/ui/include/backlinedsp/ui/CutsCounter.h",
    "core/ui/src/rack/IndicatorLogic.cpp",
    "core/ui/src/rack/AppShellLogic.cpp",
    "core/ui/src/rack/ModeNav.cpp",
    "core/ui/src/rack/CutsLogic.cpp",
    "core/ui/include/backlinedsp/ui/AppShell.h",
    "core/ui/include/backlinedsp/ui/rack/AppShellLogic.h",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Literales de texto de C++ sin comentarios (un recorrido sencillo: cadenas, caracteres y comentarios).
std::vector<std::string> literalsOf(const std::string& src)
{
    std::vector<std::string> out;
    std::size_t i = 0;
    const auto n = src.size();
    while (i < n)
    {
        const char c = src[i];
        if (c == '/' && i + 1 < n && src[i + 1] == '/')
        {
            while (i < n && src[i] != '\n')
                ++i;
        }
        else if (c == '/' && i + 1 < n && src[i + 1] == '*')
        {
            const auto end = src.find("*/", i + 2);
            i = end == std::string::npos ? n : end + 2;
        }
        else if (c == '\'' && !(i > 0 && std::isalnum(static_cast<unsigned char>(src[i - 1]))))
        {
            ++i;
            while (i < n && src[i] != '\'')
                i += src[i] == '\\' ? 2 : 1;
            ++i;
        }
        else if (c == '"')
        {
            std::string text;
            ++i;
            while (i < n && src[i] != '"')
            {
                if (src[i] == '\\' && i + 1 < n)
                {
                    text += src[i];
                    text += src[i + 1];
                    i += 2;
                }
                else
                    text += src[i++];
            }
            ++i;
            out.push_back(text);
        }
        else
            ++i;
    }
    return out;
}

bool startsWithPseudo(const std::string& text)
{
    return text.rfind("\xE2\x9F\xA6", 0) == 0; // «⟦»
}

/// Un texto con la marca de `qps-ploc` y el relleno `~`: distingue un texto pseudotraducido de una clave que falta
/// (la biblioteca también la rodea con ⟦ ⟧, pero sin relleno).
void checkPseudo(const std::string& text)
{
    INFO(text);
    CHECK(startsWithPseudo(text));
    CHECK(text.find('~') != std::string::npos);
}

/// Devuelve el idioma a `es` (y quita carpeta de usuario y avisos) al salir del caso, pase lo que pase.
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

AlertsState alerts(AlertsLook look, int count)
{
    return AlertsState{look, count};
}
} // namespace

TEST_CASE("ws299 h1 claves: toda clave que usa el codigo del grupo existe en es", "[ws299][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex call(R"re(\btr\(\s*"(app\.(?:shell|topbar)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        REQUIRE_FALSE(text.empty());
        for (auto it = std::sregex_iterator(text.begin(), text.end(), call); it != std::sregex_iterator(); ++it)
            keys.insert((*it)[1]);
    }
    CHECK(keys.size() >= 100); // hoy son 107 claves base
    for (const auto& key : keys)
    {
        INFO(key);
        CHECK(i18n::has(key));
    }
}

TEST_CASE("ws299 h1 lint: no queda texto en espanol escrito en el codigo del grupo", "[ws299][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    // Palabras sueltas que antes estaban escritas en el código (sin tilde, así que la regla de la tilde no las ve).
    const std::set<std::string> words = {"Archivo",
                                         "Ver",
                                         "Audio",
                                         "Ayuda",
                                         "Rack",
                                         "Cadena",
                                         "Cues",
                                         "Canales",
                                         "Mapping",
                                         "Avisos",
                                         "Salir",
                                         "Cancelar",
                                         "Reintentar",
                                         "Latencia ",
                                         "SHOW",
                                         "Modo SHOW",
                                         "Otra vez",
                                         "Cue ",
                                         "sig.: ",
                                         "CPU ",
                                         "Ajustes",
                                         "Sin cue",
                                         "Listado copiado",
                                         "Relanzar motor",
                                         "Cue anterior",
                                         "Cue siguiente",
                                         "Barra superior"};
    for (const auto& file : kGroupFiles)
    {
        // `CutsLogic.cpp` sólo es de este grupo en las funciones de la barra (counterText y counterAccessibleName); el
        // resto (causas, consejos, historial) es de la tarea «m».
        if (file.find("CutsLogic.cpp") != std::string::npos)
            continue;
        for (const auto& lit : literalsOf(readAll(root / file)))
        {
            INFO(file << ": " << lit);
            // Salida de desarrollo, no de la interfaz: el aviso de DBG de las capas aportadas por extensiones.
            if (lit.find("ui.extension:") != std::string::npos)
                continue;
            CHECK(words.count(lit) == 0);
            // Una letra con tilde (UTF-8 «Ã¡»…, o escapada \xC3) o una «ñ»: es texto en español.
            CHECK(lit.find('\xC3') == std::string::npos);
            CHECK(lit.find("\\xC3") == std::string::npos);
            CHECK(lit.find("\\xc3") == std::string::npos);
        }
    }
}

TEST_CASE("ws299 h1 es: los textos de la logica salen como antes", "[ws299][i18n]")
{
    REQUIRE(i18n::language() == "es");
    const char* labels[] = {"Rack", "Cadena", "Cues", "Canales", "Mapping"};
    for (std::size_t i = 0; i < kModes.size(); ++i)
        CHECK(std::string(modeLabel(kModes[i])) == labels[i]);

    CHECK(cuts::counterText(0) == "0 cortes");
    CHECK(cuts::counterText(1) == "1 corte");
    CHECK(cuts::counterText(7) == "7 cortes");
    CutsSummary one;
    one.total = 1;
    CutsSummary three;
    three.total = 3;
    CHECK(cuts::counterAccessibleName(one, false) == "1 corte de audio. Abrir el panel de cortes");
    CHECK(cuts::counterAccessibleName(three, true) == "3 cortes de audio. Cerrar el panel de cortes");

    CHECK(indicator::alertsReserve(IndicatorLevel::Full) == "99+ avisos");
    const auto label = indicator::labelFor(true, 2, alerts(AlertsLook::Amber, 1), IndicatorLevel::Full);
    CHECK(label.cuts == "2 cortes");
    CHECK(label.alerts == "1 aviso");
    CHECK(indicator::labelFor(false, 0, alerts(AlertsLook::Off, 0), IndicatorLevel::Full).alerts == "Avisos");
    CHECK(indicator::labelFor(true, 0, alerts(AlertsLook::Red, 120), IndicatorLevel::Full).alerts == "99+ avisos");
    CHECK(indicator::accessibleName(true, three, alerts(AlertsLook::Red, 2), false) ==
          "3 cortes de audio. 2 avisos sin ver, hay un fallo que afecta al sonido. Abrir el panel de avisos y cortes");
    CHECK(indicator::accessibleName(false, one, alerts(AlertsLook::Off, 0), true) ==
          "Avisos: ninguno. Cerrar el panel de avisos y cortes");
    CHECK(indicator::accessibleName(true, one, alerts(AlertsLook::Amber, 1), false) ==
          "1 corte de audio. 1 aviso sin ver. Abrir el panel de avisos y cortes");

    CloseInputs in;
    in.dirty = true;
    in.hasPath = false;
    in.sessionName = "Gira";
    const auto view = describeClose(in);
    CHECK(view.title == "\xC2\xBF"
                        "Guardar los cambios antes de salir?");
    CHECK(view.detail ==
          "\xC2\xAB"
          "Gira\xC2\xBB tiene cambios sin guardar. A\xC3\xBAn no tiene archivo: te pedir\xC3\xA1 el nombre "
          "y la carpeta.");
    in.sessionName.clear();
    CHECK(describeClose(in).detail.rfind("La sesi\xC3\xB3n tiene cambios sin guardar.", 0) == 0);
    CHECK(describeSaveFailure("").choices[1].label == "Salir sin guardar");
    CHECK(describeSaveFailure("", "No guardar").choices[1].label == "No guardar");
}

TEST_CASE("ws299 h1 es: las frases compuestas salen igual que antes en todos los casos", "[ws299][i18n]")
{
    REQUIRE(i18n::language() == "es");
    // Cierre: nombre o sin nombre x (nada, sin archivo, versión más nueva, enlace perdido).
    const std::string tail = " tiene cambios sin guardar.";
    const std::string named = "\xC2\xAB"
                              "Gira\xC2\xBB" +
                              tail;
    const std::string unnamed = "La sesi\xC3\xB3n" + tail;
    const std::string noFile = " A\xC3\xBAn no tiene archivo: te pedir\xC3\xA1 el nombre y la carpeta.";
    const std::string readOnly = " Es de una versi\xC3\xB3n m\xC3\xA1s nueva: se guardar\xC3\xA1 con otro nombre.";
    const std::string linkLost = " Se perdi\xC3\xB3 la conexi\xC3\xB3n con el motor: ahora no se puede guardar.";
    for (const bool withName : {true, false})
    {
        const std::string& base = withName ? named : unnamed;
        CloseInputs in;
        in.dirty = true;
        in.sessionName = withName ? "Gira" : "";
        CHECK(describeClose(in).detail == base);
        in.hasPath = false;
        CHECK(describeClose(in).detail == base + noFile);
        in.hasPath = true;
        in.readOnly = true;
        CHECK(describeClose(in).detail == base + readOnly);
        in.hasPath = false;
        CHECK(describeClose(in).detail == base + noFile); // sin archivo gana a versión más nueva, como antes
        in.hasPath = true;
        in.readOnly = false;
        // Con SHOW: la frase del show y, si hay cambios, la de arriba detrás.
        in.showMode = true;
        CHECK(describeClose(in).detail == "Cerrar ahora detiene el audio del show. " + base);
        in.dirty = false;
        CHECK(describeClose(in).detail == "Cerrar ahora detiene el audio del show.");
    }
    // Enlace caído (reconectando): no se puede guardar.
    CloseInputs down;
    down.dirty = true;
    down.connection = ConnectionStatus::Reconnecting;
    REQUIRE(describeClose(down).confirm);
    CHECK(describeClose(down).detail == unnamed + linkLost);
    down.sessionName = "Gira";
    CHECK(describeClose(down).detail == named + linkLost);

    // Contador de cortes con el panel cerrado y abierto: 0, 1 y n.
    for (const bool open : {false, true})
        for (const std::uint64_t n : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{7}})
        {
            CutsSummary s;
            s.total = n;
            const std::string expected = std::to_string(n) + (n == 1 ? " corte de audio. " : " cortes de audio. ") +
                                         (open ? "Cerrar el panel de cortes" : "Abrir el panel de cortes");
            CHECK(cuts::counterAccessibleName(s, open) == expected);
        }

    // Indicador: con y sin cortes x sin avisos / uno / varios / fallo x panel cerrado o abierto.
    CutsSummary two;
    two.total = 2;
    for (const bool open : {false, true})
    {
        const std::string action = open ? "Cerrar el panel de avisos y cortes" : "Abrir el panel de avisos y cortes";
        CHECK(indicator::accessibleName(false, two, alerts(AlertsLook::Off, 0), open) == "Avisos: ninguno. " + action);
        CHECK(indicator::accessibleName(false, two, alerts(AlertsLook::Amber, 1), open) ==
              "1 aviso sin ver. " + action);
        CHECK(indicator::accessibleName(false, two, alerts(AlertsLook::Amber, 4), open) ==
              "4 avisos sin ver. " + action);
        CHECK(indicator::accessibleName(false, two, alerts(AlertsLook::Red, 1), open) ==
              "1 aviso sin ver, hay un fallo que afecta al sonido. " + action);
        CHECK(indicator::accessibleName(true, two, alerts(AlertsLook::Amber, 1), open) ==
              "2 cortes de audio. 1 aviso sin ver. " + action);
        CHECK(indicator::accessibleName(true, two, alerts(AlertsLook::Red, 4), open) ==
              "2 cortes de audio. 4 avisos sin ver, hay un fallo que afecta al sonido. " + action);
        CutsSummary none;
        CHECK(indicator::accessibleName(true, none, alerts(AlertsLook::Amber, 2), open) ==
              "0 cortes de audio. 2 avisos sin ver. " + action);
    }
}

TEST_CASE("ws299 h1 qps-ploc: los textos de la barra de contadores salen entre marcas", "[ws299][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    CutsSummary many;
    many.total = 5;
    // Zona que el comparador de capturas no vigila: el contador de cortes y su indicador.
    checkPseudo(cuts::counterText(5));
    checkPseudo(cuts::counterText(1));
    checkPseudo(cuts::counterAccessibleName(many, false));
    checkPseudo(cuts::counterAccessibleName(many, true));
    const auto label = indicator::labelFor(true, 5, alerts(AlertsLook::Amber, 3), IndicatorLevel::Full);
    checkPseudo(label.cuts);
    checkPseudo(label.alerts);
    checkPseudo(indicator::labelFor(false, 0, alerts(AlertsLook::Off, 0), IndicatorLevel::Full).alerts);
    checkPseudo(indicator::alertsReserve(IndicatorLevel::Full));
    checkPseudo(indicator::accessibleName(true, many, alerts(AlertsLook::Red, 3), false));
    checkPseudo(indicator::accessibleName(false, many, alerts(AlertsLook::Off, 0), true));
    // Los números sobreviven: el marcador {count} se sustituye también en el pseudoidioma.
    CHECK(cuts::counterText(5).find('5') != std::string::npos);
    CHECK(label.alerts.find('3') != std::string::npos);
}

TEST_CASE("ws299 h1 qps-ploc: pestanas de modo, arranque y cierre salen entre marcas", "[ws299][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    for (const auto mode : kModes)
        checkPseudo(modeLabel(mode));
    CHECK(modeUnavailableReason(Mode::Rack)
              .empty()); // ningún modo está atenuado hoy; su clave la cubre el test de claves

    ShellInputs starting;
    starting.hasState = false;
    const auto view = describeShell(starting);
    checkPseudo(view.title);
    checkPseudo(view.detail);
    ShellInputs lost;
    lost.hasState = true;
    lost.connection = ConnectionStatus::Lost;
    const auto lostView = describeShell(lost);
    checkPseudo(lostView.title);
    checkPseudo(lostView.actionLabel);

    CloseInputs in;
    in.dirty = true;
    in.hasPath = false;
    in.sessionName = "Gira";
    const auto close = describeClose(in);
    checkPseudo(close.title);
    checkPseudo(close.detail);
    CHECK(close.detail.find("Gira") != std::string::npos); // el nombre de la sesión no se toca
    for (const auto& choice : close.choices)
        checkPseudo(choice.label);
    in.showMode = true;
    checkPseudo(describeClose(in).title);
    checkPseudo(describeSaving(true).title);
    checkPseudo(describeSaving(false).detail);
    const auto failure = describeSaveFailure("");
    checkPseudo(failure.title);
    checkPseudo(failure.detail);
    for (const auto& choice : failure.choices)
        checkPseudo(choice.label);
    checkPseudo(sessionFileDialogSpec("C:/Docs").openFilterName);
    // Sin nombre de sesión, el nombre de archivo propuesto sale del catálogo.
    CHECK(defaultSessionFilePath("C:/Docs", "").find("\xE2\x9F\xA6") != std::string::npos);
}
