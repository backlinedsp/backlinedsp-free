// WS-306 (h2): los textos del resto del marco (sesión y menús, paleta, avisos, pánico, teclas, resumen de carga,
// reinicio del motor) salen del catálogo. Lógica pura (sin JUCE): cada clave que usa el código existe en `es`, el
// español sale carácter a carácter como antes en todas las variantes de cada plantilla, con `qps-ploc` los textos del
// grupo salen entre ⟦ ⟧ y con `en` no queda español. Cada test fija el idioma él mismo y el guardián lo restaura a
// `es`. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/LoadSummary.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/PanicLogic.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cctype>
#include <cstdio>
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

namespace
{
// Archivos del grupo de WS-306 que quedan sin texto en español escrito (relativos a la raíz del repositorio). Fuera, a
// propósito: `UiCrashHandler.cpp` (informe de fallo para soporte, ADR-0019 §11), `SoloIndicator.h` (`kWidestText` es
// una medida del ancho, no un texto) y `KeyMap.cpp` en lo que no son avisos (nombres de tecla de teclado: «PageUp»).
const std::vector<std::string> kGroupFiles = {
    "core/ui/src/rack/SessionLogic.cpp",
    "core/ui/include/backlinedsp/ui/rack/SessionLogic.h",
    "core/ui/src/rack/PaletteLogic.cpp",
    "core/ui/src/rack/PanicLogic.cpp",
    "core/ui/include/backlinedsp/ui/rack/PanicLogic.h",
    "core/ui/src/rack/KeyMap.cpp",
    "core/ui/src/rack/LoadSummary.cpp",
    "core/ui/src/rack/NoticeLogic.cpp",
    "core/ui/src/CloseFlow.cpp",
    "core/ui/src/EngineRestart.cpp",
    "core/ui/src/EngineProcess.cpp",
    "core/ui/src/NoticePanel.cpp",
    "core/ui/src/HelpLayer.cpp",
    "core/ui/include/backlinedsp/ui/HelpLayer.h",
    "core/ui/src/TextEntryPanel.cpp",
    "core/ui/include/backlinedsp/ui/TextEntryPanel.h",
    "core/ui/src/CommandPalette.cpp",
    "core/ui/src/SoloIndicator.cpp",
};

std::string readAll(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/// Literales de texto de C++ sin comentarios.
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

/// Un texto con la marca de `qps-ploc` y el relleno `~`: distingue un texto pseudotraducido de una clave que falta.
void checkPseudo(const std::string& text)
{
    INFO(text);
    CHECK(text.rfind("\xE2\x9F\xA6", 0) == 0); // «⟦»
    CHECK(text.find('~') != std::string::npos);
}

struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

const PaletteCommand* byAction(const std::vector<PaletteCommand>& commands, PaletteAction action)
{
    for (const auto& c : commands)
        if (c.action == action)
            return &c;
    return nullptr;
}

RackState connectedState()
{
    RackState s;
    SnapshotView a;
    a.id = SnapshotId{1};
    a.name = "Intro";
    s.snapshots = {a};
    ChannelView c1;
    c1.id = ChannelId{1};
    c1.name = "Voz";
    ChannelView c2;
    c2.id = ChannelId{2};
    s.channels = {c1, c2};
    RecentSession r;
    r.path = "C:/s/Gira.backline";
    r.name = "Gira";
    RecentSession r2;
    r2.path = "C:/s/Otra.backline";
    s.recentSessions = {r, r2};
    return s;
}

} // namespace

TEST_CASE("ws306 h2 claves: toda clave que usa el codigo del grupo existe en es", "[ws306][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::regex call(R"re(\btr\(\s*"(app\.(?:shell|palette|panic|notice)\.[A-Za-z0-9_.]+)")re");
    std::set<std::string> keys;
    for (const auto& file : kGroupFiles)
    {
        const auto text = readAll(root / file);
        REQUIRE_FALSE(text.empty());
        for (auto it = std::sregex_iterator(text.begin(), text.end(), call); it != std::sregex_iterator(); ++it)
            keys.insert((*it)[1]);
    }
    CHECK(keys.size() >= 90);
    for (const auto& key : keys)
    {
        INFO(key);
        // Una clave con plural (`closeFloating`) existe como `_one` / `_other`.
        CHECK((i18n::has(key) || i18n::has(key + "_other")));
    }
}

TEST_CASE("ws306 h2 lint: no queda texto en espanol escrito en el codigo del grupo", "[ws306][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::set<std::string> words = {"Cancelar",
                                         "Guardar",
                                         "No guardar",
                                         "Cerrar",
                                         "Copiar",
                                         "Avisos",
                                         "Ayuda",
                                         "Nombre",
                                         "Aceptar",
                                         "Plugins",
                                         "Sin resultados",
                                         "Sin asignar",
                                         "Sin título",
                                         "Salir",
                                         "Archivo",
                                         "hoy",
                                         "ayer",
                                         "ninguno",
                                         "sin enlace",
                                         "ERROR",
                                         "FALTA",
                                         "CORREGIDO",
                                         "DESCARTADO",
                                         "CONSERVADO",
                                         "Recall cue ",
                                         "Cue anterior",
                                         "Cue siguiente",
                                         "snapshot",
                                         "Rack",
                                         "Cadena",
                                         "Cues",
                                         "Canales",
                                         "Mapping",
                                         "Espacio",
                                         "Intro",
                                         "Supr",
                                         "Retroceso",
                                         "Izquierda",
                                         "Derecha",
                                         "Arriba",
                                         "Abajo",
                                         "Inicio",
                                         "Fin",
                                         "Entrada de texto",
                                         "Paleta de comandos"};
    for (const auto& file : kGroupFiles)
    {
        for (const auto& lit : literalsOf(readAll(root / file)))
        {
            INFO(file << ": " << lit);
            CHECK(words.count(lit) == 0);
            // Una letra con tilde (UTF-8 «Ã¡»…, o escapada \xC3) o una «ñ»: es texto en español.
            CHECK(lit.find('\xC3') == std::string::npos);
            CHECK(lit.find("\\xC3") == std::string::npos);
            CHECK(lit.find("\\xc3") == std::string::npos);
        }
    }
}

TEST_CASE("ws306 h2 es: el panico sale como antes en todas las variantes", "[ws306][i18n]")
{
    REQUIRE(i18n::language() == "es");
    CHECK(formatPanicDuration(0) == "0 s");
    CHECK(formatPanicDuration(12000) == "12 s");
    CHECK(formatPanicDuration(59999) == "59 s");
    CHECK(formatPanicDuration(65000) == "1 min 05 s");
    CHECK(formatPanicDuration(3599000) == "59 min 59 s");
    CHECK(formatPanicDuration(3720000) == "1 h 02 min");
    CHECK(formatPanicDuration(7 * 3600 * 1000LL + 30 * 60 * 1000LL) == "7 h 30 min");
    PanicInfo off;
    PanicInfo unknown;
    unknown.on = true; // sin reloj: no se inventa el tiempo
    PanicInfo timed;
    timed.on = true;
    timed.sinceMs = 1000;
    timed.clockMs = 13000;
    timed.clockLocalMs = 100;
    CHECK(panicStatusText(off, 0).empty());
    CHECK(panicStatusText(unknown, 0) == "activo");
    CHECK(panicStatusText(timed, 100) == "activo \xC2\xB7 12 s");
    CHECK(panicButtonText(off, 0) == "P\xC3\x81NICO");
    CHECK(panicButtonText(unknown, 0) == "P\xC3\x81NICO\nactivo");
    CHECK(panicButtonText(timed, 100) == "P\xC3\x81NICO\nactivo \xC2\xB7 12 s");
    CHECK(panicAccessibleName(off, 0) == "Bot\xC3\xB3n de p\xC3\xA1nico, desactivado");
    CHECK(panicAccessibleName(unknown, 0) == "Bot\xC3\xB3n de p\xC3\xA1nico, activo");
    CHECK(panicAccessibleName(timed, 100) == "Bot\xC3\xB3n de p\xC3\xA1nico, activo desde hace 12 s");
    CHECK(panicHoldHint() == "Mant\xC3\xA9n pulsado P\xC3\x81NICO 1 s para desactivarlo");
    CHECK(panicLearnLockText(false).empty());
    CHECK(panicLearnLockText(true) == "Aprender el MIDI del p\xC3\xA1nico no est\xC3\xA1 disponible con el modo SHOW "
                                      "activo. Un pedal ya asignado sigue funcionando.");
    CHECK(describePanicBinding(ControlInfo{}, false).text == "Sin asignar");
}

TEST_CASE("ws306 h2 es: la paleta de comandos sale como antes", "[ws306][i18n]")
{
    REQUIRE(i18n::language() == "es");
    auto state = connectedState();
    state.sessionRecovered = true;
    state.sessionRecoveredOriginal = "C:/s/Gira.backline";
    const auto keys = KeyMap::defaults();
    const auto cmds = buildPaletteCommands(state, true, keys, false, 1, true);
    const auto title = [&](PaletteAction a) { return byAction(cmds, a) ? byAction(cmds, a)->title : std::string("?"); };
    CHECK(title(PaletteAction::ShowRack) == "Rack");
    CHECK(title(PaletteAction::ShowChain) == "Cadena");
    CHECK(title(PaletteAction::ShowCues) == "Cues");
    CHECK(title(PaletteAction::ShowPlugins) == "Plugins");
    CHECK(title(PaletteAction::ShowChannels) == "Canales");
    CHECK(title(PaletteAction::ShowIo) == "Canales \xE2\x80\xBA Dispositivo (I/O)");
    CHECK(title(PaletteAction::ShowMapping) == "Mapping");
    CHECK(title(PaletteAction::OpenSettings) == "Ajustes (MIDI, apariencia y datos)");
    CHECK(title(PaletteAction::OpenLoadNotices) == "Avisos de carga\xE2\x80\xA6");
    CHECK(byAction(cmds, PaletteAction::OpenLoadNotices)->alias ==
          "detalles sesion abrir corregido falta plugins version");
    CHECK(title(PaletteAction::CloseFloating) == "Cerrar la ventana de plugin abierta");
    CHECK(title(PaletteAction::PanicOn) == "P\xC3\xA1nico: activar (bypass global)");
    CHECK(title(PaletteAction::EnableShowMode) == "Activar modo SHOW");
    CHECK(title(PaletteAction::SaveSession) == "Guardar sesi\xC3\xB3n");
    CHECK(title(PaletteAction::SaveSessionAs) == "Guardar sesi\xC3\xB3n como\xE2\x80\xA6");
    CHECK(title(PaletteAction::NewSession) == "Nueva sesi\xC3\xB3n");
    CHECK(title(PaletteAction::OpenSession) == "Abrir sesi\xC3\xB3n\xE2\x80\xA6");
    const auto* recent = byAction(cmds, PaletteAction::OpenRecentSession);
    REQUIRE(recent != nullptr);
    CHECK(recent->title == "Abrir reciente: Gira");
    CHECK(recent->alias == "sesion reciente abrir");
    CHECK(title(PaletteAction::RevertSession) == "Volver a la versi\xC3\xB3n guardada");
    CHECK(byAction(cmds, PaletteAction::RevertSession)->alias == "sesion recuperada autoguardado descartar");
    CHECK(title(PaletteAction::PairTablet) == "Emparejar una tablet (red local y c\xC3\xB3"
                                              "digo QR)");
    CHECK(title(PaletteAction::SnapshotPrevious) == "Cue anterior");
    CHECK(title(PaletteAction::SnapshotNext) == "Cue siguiente");
    CHECK(byAction(cmds, PaletteAction::SnapshotNext)->alias == "paso de snapshot");
    CHECK(title(PaletteAction::RecallSnapshot) == "Recall cue Intro");
    CHECK(byAction(cmds, PaletteAction::RecallSnapshot)->alias == "snapshot");
    // Ir a canal: sin nombre y con nombre.
    std::vector<std::string> goTo;
    for (const auto& c : cmds)
        if (c.action == PaletteAction::GoToChannel)
            goTo.push_back(c.title);
    REQUIRE(goTo.size() == 2);
    CHECK(goTo[0] == "Ir a canal 1 \xC2\xB7 Voz");
    CHECK(goTo[1] == "Ir a canal 2");
    // Ventanas flotantes: una y varias; pánico activo.
    state.panic.on = true;
    const auto many = buildPaletteCommands(state, true, keys, false, 3, false);
    CHECK(byAction(many, PaletteAction::CloseFloating)->title == "Cerrar todas las ventanas de plugins (3)");
    CHECK(byAction(many, PaletteAction::PanicOff)->title == "P\xC3\xA1nico: desactivar");
    CHECK(byAction(many, PaletteAction::OpenLoadNotices) == nullptr);
    // La búsqueda sigue funcionando con el alias.
    CHECK_FALSE(filterPaletteCommands(cmds, "snapshot").empty());
    CHECK_FALSE(filterPaletteCommands(cmds, "autoguardado").empty());
}

TEST_CASE("ws306 h2 es: los textos de sesion salen como antes en todas las variantes", "[ws306][i18n]")
{
    REQUIRE(i18n::language() == "es");
    CHECK(sessionLabel("", false) == "Sin t\xC3\xADtulo");
    CHECK(sessionLabel("", true) == "Sin t\xC3\xADtulo \xE2\x97\x8F");
    CHECK(sessionLabel("Gira", true) == "Gira \xE2\x97\x8F");
    CHECK(sessionWindowTitle("Gira", false, "") == "Gira \xE2\x80\x94 BacklineDSP");
    CHECK(sessionWindowTitle("", true, "Otro") == "Sin t\xC3\xADtulo \xE2\x97\x8F \xE2\x80\x94 Otro");

    // Pregunta de cambios antes de crear / abrir: con y sin nombre x sin archivo / versión nueva / normal.
    for (const auto kind : {SessionRequestKind::New, SessionRequestKind::OpenPath})
        for (const bool named : {true, false})
        {
            SessionContext c;
            c.name = named ? "Gira" : "";
            const std::string what =
                kind == SessionRequestKind::New ? "crear una sesi\xC3\xB3n nueva" : "abrir otra sesi\xC3\xB3n";
            const std::string who = named ? "\xC2\xAB"
                                            "Gira\xC2\xBB"
                                          : "la sesi\xC3\xB3n";
            const std::string title = "\xC2\xBF"
                                      "Guardar los cambios de " +
                                      who + " antes de " + what + "?";
            c.hasPath = true;
            auto v = describeUnsavedForSession(c, kind);
            CHECK(v.title == title);
            CHECK(v.detail == "Si no los guardas, se pierden.");
            c.readOnly = true;
            CHECK(describeUnsavedForSession(c, kind).detail ==
                  "Si no los guardas, se pierden. Es de una versi\xC3\xB3n m\xC3\xA1s nueva: se guardar\xC3\xA1 con "
                  "otro nombre.");
            c.hasPath = false;
            CHECK(
                describeUnsavedForSession(c, kind).detail ==
                "Si no los guardas, se pierden. A\xC3\xBAn no tiene archivo: te pedir\xC3\xA1 el nombre y la carpeta.");
            REQUIRE(v.choices.size() == 3);
            CHECK(v.choices[0].label == "Guardar");
            CHECK(v.choices[1].label == "No guardar");
            CHECK(v.choices[2].label == "Cancelar");
        }

    // Volver a la versión guardada: guardada / nunca guardada x con y sin nombre.
    SessionContext rc;
    rc.recovered = true;
    for (const bool saved : {true, false})
        for (const bool named : {true, false})
        {
            rc.recoveredOriginal = saved ? "C:/a/Gira.backline" : "";
            rc.name = named ? "Gira" : "";
            const std::string who = named ? "\xC2\xAB"
                                            "Gira\xC2\xBB"
                                          : "la sesi\xC3\xB3n";
            const auto v = describeRevertConfirm(rc);
            CHECK(v.title == "\xC2\xBF"
                             "Volver a la versi\xC3\xB3n guardada?");
            CHECK(v.detail == (saved ? "Se descartan los cambios recuperados de " + who +
                                           " y se abre el archivo guardado. No se puede deshacer."
                                     : who + " no se lleg\xC3\xB3 a guardar: se descartan los cambios recuperados y "
                                             "queda una sesi\xC3\xB3n vac\xC3\xAD"
                                             "a. No se puede deshacer."));
            CHECK(v.choices[0].label == (saved ? "Volver a la versi\xC3\xB3n guardada" : "Descartar lo recuperado"));
            CHECK(v.choices[1].label == "Cancelar");
        }
    const auto restart = describeRestartConfirm();
    CHECK(restart.title == "\xC2\xBF"
                           "Reiniciar el motor?");
    CHECK(restart.detail == "El audio se corta unos segundos mientras el motor se reinicia. Los cambios sin guardar se "
                            "guardan antes.");
    CHECK(restart.choices[0].label == "Reiniciar el motor");

    // Razones de bloqueo.
    SessionContext off;
    off.connected = false;
    CHECK(planSessionRequest({SessionRequestKind::Save, {}}, off).reason ==
          "Sin conexi\xC3\xB3n con el motor: ahora no se pueden abrir, crear ni guardar sesiones.");
    SessionContext show;
    show.connected = true;
    show.showMode = true;
    CHECK(planSessionRequest({SessionRequestKind::New, {}}, show).reason ==
          "El modo SHOW est\xC3\xA1 activo: sal de \xC3\xA9l para abrir o crear otra sesi\xC3\xB3n.");
    CHECK(planSessionRequest({SessionRequestKind::Revert, {}}, show).reason ==
          "El modo SHOW est\xC3\xA1 activo: sal de \xC3\xA9l para volver a la versi\xC3\xB3n guardada.");
    SessionContext plain;
    plain.connected = true;
    CHECK(planSessionRequest({SessionRequestKind::Revert, {}}, plain).reason ==
          "Esta sesi\xC3\xB3n no viene de un autoguardado: no hay nada que descartar.");

    // Fallos: con y sin nombre x con y sin motivo (con punto final del motor).
    CHECK(textOpenFailed("C:/a/Gira.backline", "archivo da\xC3\xB1"
                                               "ado.") == "No se pudo abrir \xC2\xAB"
                                                          "Gira\xC2\xBB: archivo da\xC3\xB1"
                                                          "ado.");
    CHECK(textOpenFailed("C:/a/Gira.backline", "") == "No se pudo abrir \xC2\xAB"
                                                      "Gira\xC2\xBB: el archivo no se pudo leer.");
    CHECK(textOpenFailed("", "x") == "No se pudo abrir la sesi\xC3\xB3n: x.");
    CHECK(textOpenFailed("", "") == "No se pudo abrir la sesi\xC3\xB3n: el archivo no se pudo leer.");
    CHECK(textSaveFailed("Gira", "disco lleno") == "No se pudo guardar \xC2\xAB"
                                                   "Gira\xC2\xBB: disco lleno.");
    CHECK(textSaveFailed("Gira", "") == "No se pudo guardar \xC2\xAB"
                                        "Gira\xC2\xBB: el motor no pudo escribir el archivo.");
    CHECK(textSaveFailed("", "disco lleno") == "No se pudo guardar la sesi\xC3\xB3n: disco lleno.");
    CHECK(textSaveFailed("", "") == "No se pudo guardar la sesi\xC3\xB3n: el motor no pudo escribir el archivo.");
    CHECK(textSessionActionFailed(SessionRequestKind::New, "x") == "No se pudo crear una sesi\xC3\xB3n nueva: x.");
    CHECK(textSessionActionFailed(SessionRequestKind::New, "") ==
          "No se pudo crear una sesi\xC3\xB3n nueva: el motor no lo hizo.");
    CHECK(textSessionActionFailed(SessionRequestKind::Revert, "x") ==
          "No se pudo volver a la versi\xC3\xB3n guardada: x.");
    CHECK(textSessionActionFailed(SessionRequestKind::Revert, "") ==
          "No se pudo volver a la versi\xC3\xB3n guardada: el motor no lo hizo.");
    CHECK(textSessionActionFailed(SessionRequestKind::Open, "x") == "No se pudo abrir la sesi\xC3\xB3n: x.");
    CHECK(textSessionActionFailed(SessionRequestKind::OpenPath, "") ==
          "No se pudo abrir la sesi\xC3\xB3n: el motor no lo hizo.");
    CHECK(textSessionActionFailed(SessionRequestKind::Save, "x") == "No se pudo guardar la sesi\xC3\xB3n: x.");
    CHECK(textSessionActionFailed(SessionRequestKind::SaveAs, "") ==
          "No se pudo guardar la sesi\xC3\xB3n: el motor no lo hizo.");
    CHECK(textExternalOpenBlockedByShow("C:/a/Gira.wstage") ==
          "No se abri\xC3\xB3 \xC2\xAB"
          "Gira\xC2\xBB: el modo SHOW est\xC3\xA1 activo. Sal de \xC3\xA9l para abrir otra sesi\xC3\xB3n.");
    CHECK(textExternalOpenNotSession("C:/a/Gira.txt") ==
          "No se abri\xC3\xB3 \xC2\xAB"
          "Gira\xC2\xBB: no es una sesi\xC3\xB3n de BacklineDSP (.backline o .wstage).");
    CHECK(textRecoveryKept() == "No se pudo apartar un autoguardado de la sesi\xC3\xB3n anterior; se conserva en la "
                                "carpeta de datos.");

    // Recuperación: nombre x hora x SHOW (guardada o no).
    for (const bool named : {true, false})
        for (const bool clock : {true, false})
            for (const int showKind : {0, 1, 2})
            {
                RackState s;
                s.showName = named ? "Gira" : "";
                s.showMode = showKind != 0;
                s.sessionRecoveredOriginal = showKind == 2 ? "" : "C:/a/Gira.backline";
                const auto n = describeRecovery(s, clock ? "21:14" : "");
                std::string expected = "Se han recuperado los cambios sin guardar de ";
                expected += named ? "\xC2\xAB"
                                    "Gira\xC2\xBB"
                                  : "la sesi\xC3\xB3n anterior";
                if (clock)
                    expected += " (de las 21:14)";
                expected += ".";
                if (showKind == 1)
                    expected += " Sal del modo SHOW para volver a la versi\xC3\xB3n guardada.";
                if (showKind == 2)
                    expected += " Sal del modo SHOW para descartarlos.";
                CHECK(n.text == expected);
                CHECK(n.action == (showKind == 2 || (showKind == 0 && s.sessionRecoveredOriginal.empty())
                                       ? "Descartar lo recuperado"
                                       : "Volver a la versi\xC3\xB3n guardada"));
                CHECK(n.actionEnabled == (showKind == 0));
            }
}

TEST_CASE("ws306 h2 es: menus, teclas y fechas salen como antes", "[ws306][i18n]")
{
    REQUIRE(i18n::language() == "es");
    // Atajos: cada combinación de modificadores en Windows y Mac.
    struct Row
    {
        bool p, a, s;
        const char* pc;
        const char* mac;
    };
    const Row rows[] = {{false, false, false, "K", "K"},
                        {true, false, false, "Ctrl+K", "Cmd+K"},
                        {false, true, false, "Alt+K", "Opci\xC3\xB3n+K"},
                        {false, false, true, "May\xC3\xBAs+K", "May\xC3\xBAs+K"},
                        {true, true, false, "Ctrl+Alt+K", "Cmd+Opci\xC3\xB3n+K"},
                        {true, false, true, "Ctrl+May\xC3\xBAs+K", "Cmd+May\xC3\xBAs+K"},
                        {false, true, true, "Alt+May\xC3\xBAs+K", "Opci\xC3\xB3n+May\xC3\xBAs+K"},
                        {true, true, true, "Ctrl+Alt+May\xC3\xBAs+K", "Cmd+Opci\xC3\xB3n+May\xC3\xBAs+K"}};
    for (const auto& r : rows)
    {
        KeyChord c{letterKey('K'), r.p, r.s, r.a};
        CHECK(menuShortcutLabel(c, false) == r.pc);
        CHECK(menuShortcutLabel(c, true) == r.mac);
    }
    const std::pair<Key, const char*> names[] = {{Key::Space, "Espacio"},
                                                 {Key::Enter, "Intro"},
                                                 {Key::Escape, "Esc"},
                                                 {Key::Backspace, "Retroceso"},
                                                 {Key::Delete, "Supr"},
                                                 {Key::Left, "Izquierda"},
                                                 {Key::Right, "Derecha"},
                                                 {Key::Up, "Arriba"},
                                                 {Key::Down, "Abajo"},
                                                 {Key::PageUp, "ReP\xC3\xA1g"},
                                                 {Key::PageDown, "AvP\xC3\xA1g"},
                                                 {Key::Home, "Inicio"},
                                                 {Key::End, "Fin"},
                                                 {functionKey(2), "F2"},
                                                 {digitKey(3), "3"}};
    for (const auto& [key, name] : names)
        CHECK(menuShortcutLabel(KeyChord{key, false, false, false}, false) == name);
    CHECK(menuShortcutLabel(KeyChord{Key::Space, true, false, false}, false) == "Ctrl+Espacio");
    CHECK(menuShortcutLabel(KeyChord{}, false).empty());

    // Fechas relativas de las sesiones recientes: hoy, ayer, hace N días, fecha corta con y sin año.
    DateClock clock;
    clock.nowEpochSeconds = 1764000000; // 2025-11-24T16:00:00Z
    CHECK(recentSessionAgeLabel("2025-11-24T10:00:00Z", clock) == "hoy");
    CHECK(recentSessionAgeLabel("2025-11-23T10:00:00Z", clock) == "ayer");
    CHECK(recentSessionAgeLabel("2025-11-20T10:00:00Z", clock) == "hace 4 d\xC3\xAD"
                                                                  "as");
    CHECK(recentSessionAgeLabel("2025-11-12T10:00:00Z", clock) == "12 nov");
    CHECK(recentSessionAgeLabel("2025-01-02T10:00:00Z", clock) == "2 ene");
    CHECK(recentSessionAgeLabel("2024-08-30T10:00:00Z", clock) == "30 ago 2024");
    const char* months[] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"};
    for (int m = 1; m <= 12; ++m)
    {
        char iso[32];
        std::snprintf(iso, sizeof iso, "2025-%02d-01T10:00:00Z", m);
        if (m >= 11)
            continue; // noviembre y diciembre se prueban aparte
        CHECK(recentSessionAgeLabel(iso, clock) == std::string("1 ") + months[m - 1]);
    }
    CHECK(recentSessionAgeLabel("2025-11-01T10:00:00Z", clock) == "1 nov");
    CHECK(recentSessionAgeLabel("2024-12-01T10:00:00Z", clock) == "1 dic 2024");

    // Barra de menús: títulos, motivos y entradas.
    auto state = connectedState();
    state.panic.on = true;
    MenuExtras extras;
    extras.noticesAvailable = false;
    extras.dialogOpen = true;
    const auto menus = buildMenus(state, true, KeyMap::defaults(), extras);
    REQUIRE(menus.size() == 4);
    CHECK(menus[0].title == "Archivo");
    CHECK(menus[1].title == "Ver");
    CHECK(menus[2].title == "Audio");
    CHECK(menus[3].title == "Ayuda");
    std::vector<std::string> labels;
    for (const auto& m : menus)
        for (const auto& item : m.items)
            labels.push_back(item.label);
    const std::vector<std::string> expected = {"Nueva sesi\xC3\xB3n",
                                               "Abrir\xE2\x80\xA6",
                                               "Abrir reciente",
                                               "",
                                               "Guardar",
                                               "Guardar como\xE2\x80\xA6",
                                               "",
                                               "Mostrar en el explorador",
                                               "Ajustes\xE2\x80\xA6",
                                               "",
                                               "Salir",
                                               "Rack",
                                               "Cadena",
                                               "Cues",
                                               "Canales",
                                               "Mapping",
                                               "",
                                               "Biblioteca de plugins",
                                               "Paleta de \xC3\xB3rdenes",
                                               "Avisos de carga\xE2\x80\xA6",
                                               "Dispositivo\xE2\x80\xA6",
                                               "",
                                               "Desactivar p\xC3\xA1nico",
                                               "Modo SHOW",
                                               "Emparejar una tablet\xE2\x80\xA6",
                                               "",
                                               "Reiniciar el motor\xE2\x80\xA6",
                                               "Ayuda en pantalla \xC2\xAB?\xC2\xBB",
                                               "Informe de diagn\xC3\xB3stico\xE2\x80\xA6",
                                               "Avisos de terceros",
                                               "Versi\xC3\xB3n y datos\xE2\x80\xA6"};
    CHECK(labels == expected);
    // Motivos: recientes, sin sesión, sin enlace, SHOW.
    CHECK(menus[0].items[2].children[0].label == "Gira");
    CHECK(menus[0].items[2].children[1].label == "Otra");
    CHECK(menus[0].items[7].shortcut == "a\xC3\xBAn sin guardar");
    CHECK(menus[1].items[8].shortcut == "ninguno");
    CHECK(menus[3].items[1].shortcut == "di\xC3\xA1logo abierto");
    CHECK(menus[3].items[2].shortcut == "no se encontr\xC3\xB3 el archivo");
    CHECK(menuShowReason() == "bloqueado en SHOW");
    const auto down = buildMenus(state, false, KeyMap::defaults(), extras);
    CHECK(down[0].items[0].shortcut == "sin conexi\xC3\xB3n");
    state.showMode = true;
    const auto showing = buildMenus(state, true, KeyMap::defaults(), extras);
    CHECK(showing[0].items[0].shortcut == "bloqueado en SHOW");
    CHECK(showing[2].items[3].shortcut == "mant\xC3\xA9n pulsado SHOW para salir");
    state.showMode = false;
    state.recentSessions.clear();
    CHECK(buildMenus(state, true, KeyMap::defaults(), extras)[0].items[2].children[0].label ==
          "Sin sesiones recientes");
    state.recentSessions = connectedState().recentSessions;
    state.recentSessions[0].exists = false;
    const auto missing = buildMenus(state, true, KeyMap::defaults(), extras);
    CHECK(missing[0].items[2].children[0].shortcut == "no se encuentra");
    CHECK(missing[0].items[2].children.back().label == "Vaciar la lista");
}

TEST_CASE("ws306 h2 es: avisos de teclas y resumen de carga salen como antes", "[ws306][i18n]")
{
    REQUIRE(i18n::language() == "es");
    KeyMap keys = KeyMap::defaults();
    keys.setSnapshotKeys({{SnapshotId{1}, "Uno", "F2"},
                          {SnapshotId{2}, "Dos", "F2"},
                          {SnapshotId{3}, "Tres", "ctrl+k"},
                          {SnapshotId{4}, "Cuatro", "zz zz"}});
    const auto warning = keys.warningText();
    CHECK(warning.find("Tecla F2 repetida: dispara \xC2\xABUno\xC2\xBB y se ignora \xC2\xAB"
                       "Dos\xC2\xBB.") != std::string::npos);
    CHECK(warning.find("La tecla \xC2\xAB"
                       "ctrl+k\xC2\xBB de \xC2\xAB"
                       "Tres\xC2\xBB est\xC3\xA1 reservada por la app.") != std::string::npos);
    CHECK(warning.find("La tecla \xC2\xAB"
                       "zz zz\xC2\xBB de \xC2\xAB"
                       "Cuatro\xC2\xBB no se entiende.") != std::string::npos);

    // Resumen de carga: combinaciones de partes (corregido, falta, error, otra versión) con y sin nombre.
    const auto build = [](int corrected, int missing, int errors, bool foreign, const std::string& name)
    {
        LoadReport r;
        r.sessionName = name;
        r.corrected = corrected;
        r.missing = missing;
        r.errors = errors;
        r.foreign = foreign;
        return r;
    };
    CHECK(summaryText(build(0, 0, 0, false, "Gira")).empty());
    CHECK(summaryText(build(1, 0, 0, false, "Gira")) == "Al abrir \xC2\xAB"
                                                        "Gira\xC2\xBB se corrigi\xC3\xB3 1 cosa.");
    CHECK(summaryText(build(3, 0, 0, false, "")) == "Al abrir la sesi\xC3\xB3n se corrigieron 3 cosas.");
    CHECK(summaryText(build(3, 1, 0, false, "Gira")) == "Al abrir \xC2\xAB"
                                                        "Gira\xC2\xBB se corrigieron 3 cosas y falta 1 plugin.");
    CHECK(summaryText(build(0, 2, 1, false, "Gira")) == "Al abrir \xC2\xAB"
                                                        "Gira\xC2\xBB faltan 2 plugins y hay 1 error.");
    CHECK(summaryText(build(3, 2, 4, false, "")) ==
          "Al abrir la sesi\xC3\xB3n se corrigieron 3 cosas, faltan 2 plugins y hay 4 errores.");
    CHECK(summaryText(build(3, 2, 4, true, "Gira")) ==
          "Al abrir \xC2\xAB"
          "Gira\xC2\xBB se corrigieron 3 cosas, faltan 2 plugins, hay 4 errores y trae cosas de otra versi\xC3\xB3n.");
    CHECK(summaryText(build(0, 0, 0, true, "Gira")) == "Al abrir \xC2\xAB"
                                                       "Gira\xC2\xBB hay cosas de otra versi\xC3\xB3n.");
    CHECK(summaryText(build(0, 0, 0, true, "")) == "Al abrir la sesi\xC3\xB3n hay cosas de otra versi\xC3\xB3n.");
    CHECK(detailsTitle(build(1, 0, 0, false, "Gira")) == "Al abrir \xC2\xAB"
                                                         "Gira\xC2\xBB");
    CHECK(detailsTitle(build(1, 0, 0, false, "")) == "Al abrir la sesi\xC3\xB3n");
    auto report = build(1, 0, 0, false, "Gira");
    report.lines.push_back({DetailKind::Corrected, "CORREGIDO", "algo"});
    CHECK(copyText(report, "24 nov") == "Al abrir \xC2\xAB"
                                        "Gira\xC2\xBB \xC2\xB7 24 nov\nCORREGIDO: algo\n");

    // Etiquetas y línea de plugin que falta.
    LoadTracker tracker;
    tracker.setSession("s1", "Gira");
    tracker.setMissing({{"EQ Foo", "VST3"}});
    tracker.onNotice(1, {"session.newerSchema", "m1", false});
    tracker.onNotice(1, {"session.gainOutOfRange", "m2", false});
    tracker.onNotice(1, {"session.routingCycle", "m3", false});
    tracker.onNotice(1, {"session.foreignDataKept", "m4", false});
    tracker.onNotice(1, {"x", "m5", true});
    std::vector<std::string> labels;
    std::vector<std::string> texts;
    for (const auto& l : tracker.report().lines)
    {
        labels.push_back(l.label);
        texts.push_back(l.text);
    }
    const std::vector<std::string> wantLabels = {"ERROR",     "FALTA",      "CONSERVADO",
                                                 "CORREGIDO", "DESCARTADO", "OTRA VERSI\xC3\x93N"};
    CHECK(labels == wantLabels);
    CHECK(texts[1] == "Falta EQ Foo (VST3); se conservan su estado y sus par\xC3\xA1metros");
}

TEST_CASE("ws306 h2 qps-ploc: los textos del grupo salen entre marcas", "[ws306][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    PanicInfo on;
    on.on = true;
    PanicInfo timed = on;
    timed.sinceMs = 1000;
    timed.clockMs = 13000;
    timed.clockLocalMs = 100;
    checkPseudo(panicButtonText(PanicInfo{}, 0));
    checkPseudo(panicButtonText(timed, 100));
    checkPseudo(panicAccessibleName(PanicInfo{}, 0));
    checkPseudo(panicAccessibleName(timed, 100));
    checkPseudo(panicStatusText(on, 0));
    checkPseudo(panicHoldHint());
    checkPseudo(panicLearnLockText(true));
    checkPseudo(describePanicBinding(ControlInfo{}, false).text);
    checkPseudo(sessionLabel("", false));
    CHECK(sessionLabel("Gira", true).find("Gira") != std::string::npos);
    checkPseudo(sessionWindowTitle("", false, ""));
    SessionContext c;
    c.name = "Gira";
    const auto ask = describeUnsavedForSession(c, SessionRequestKind::New);
    checkPseudo(ask.title);
    checkPseudo(ask.detail);
    CHECK(ask.title.find("Gira") != std::string::npos); // el nombre de la sesión no se toca
    for (const auto& choice : ask.choices)
        checkPseudo(choice.label);
    checkPseudo(describeRestartConfirm().detail);
    c.recovered = true;
    checkPseudo(describeRevertConfirm(c).detail);
    checkPseudo(textOpenFailed("C:/a/Gira.backline", ""));
    checkPseudo(textSaveFailed("Gira", "disco lleno"));
    checkPseudo(textSessionActionFailed(SessionRequestKind::New, ""));
    checkPseudo(textExternalOpenBlockedByShow("C:/a/Gira.backline"));
    checkPseudo(textExternalOpenNotSession("C:/a/Gira.txt"));
    checkPseudo(textRecoveryKept());
    RackState rs;
    rs.showName = "Gira";
    checkPseudo(describeRecovery(rs, "21:14").text);
    checkPseudo(describeRecovery(rs, "21:14").action);
    checkPseudo(menuShortcutLabel(KeyChord{Key::Space, true, false, true}, false));
    checkPseudo(menuShortcutLabel(KeyChord{Key::Left, false, false, false}, false));
    checkPseudo(menuShowReason());
    const auto menus = buildMenus(connectedState(), true, KeyMap::defaults(), MenuExtras{});
    for (const auto& m : menus)
    {
        checkPseudo(m.title);
        for (const auto& item : m.items)
            if (!item.separator && item.label.find("Gira") == std::string::npos && item.label != "Otra")
                checkPseudo(item.label);
    }
    // Paleta y su búsqueda.
    auto state = connectedState();
    state.sessionRecovered = true;
    const auto cmds = buildPaletteCommands(state, true, KeyMap::defaults(), false, 2, true);
    for (const auto& cmd : cmds)
        checkPseudo(cmd.title);
    KeyMap keys = KeyMap::defaults();
    keys.setSnapshotKeys({{SnapshotId{1}, "Uno", "F2"}, {SnapshotId{2}, "Dos", "F2"}});
    checkPseudo(keys.warningText());
    // Resumen de carga y fecha de sesión reciente.
    LoadReport r;
    r.sessionName = "Gira";
    r.corrected = 2;
    r.missing = 1;
    r.foreign = true;
    checkPseudo(summaryText(r));
    checkPseudo(detailsTitle(r));
    DateClock clock;
    clock.nowEpochSeconds = 1764000000;
    checkPseudo(recentSessionAgeLabel("2025-11-23T10:00:00Z", clock));
    checkPseudo(recentSessionAgeLabel("2025-11-12T10:00:00Z", clock));
}

TEST_CASE("ws306 h2 en: el marco sale en ingles", "[ws306][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    PanicInfo timed;
    timed.on = true;
    timed.sinceMs = 1000;
    timed.clockMs = 13000;
    timed.clockLocalMs = 100;
    CHECK(panicButtonText(PanicInfo{}, 0) == "PANIC");
    CHECK(panicButtonText(timed, 100) == "PANIC\non \xC2\xB7 12 s");
    CHECK(panicAccessibleName(timed, 100) == "Panic button, on for 12 s");
    CHECK(sessionLabel("", true) == "Untitled \xE2\x97\x8F");
    CHECK(sessionWindowTitle("", false, "") == "Untitled \xE2\x80\x94 BacklineDSP");
    CHECK(menuShortcutLabel(KeyChord{Key::Space, true, false, true}, false) == "Ctrl+Alt+Space");
    CHECK(menuShortcutLabel(KeyChord{letterKey('S'), true, true, false}, true) == "Cmd+Shift+S");
    LoadReport r;
    r.sessionName = "Gira";
    r.corrected = 3;
    r.missing = 1;
    r.errors = 2;
    CHECK(summaryText(r) == "When opening \xE2\x80\x9C"
                            "Gira\xE2\x80\x9D, 3 things were fixed, 1 plugin is missing and there are 2 errors.");
    CHECK(textSaveFailed("", "") == "Couldn't save the session: the engine couldn't write the file.");
    DateClock clock;
    clock.nowEpochSeconds = 1764000000;
    CHECK(recentSessionAgeLabel("2025-11-12T10:00:00Z", clock) == "Nov 12");
    CHECK(recentSessionAgeLabel("2024-08-30T10:00:00Z", clock) == "Aug 30, 2024");
    CHECK(recentSessionAgeLabel("2025-11-20T10:00:00Z", clock) == "4 days ago");
    auto state = connectedState();
    const auto cmds = buildPaletteCommands(state, true, KeyMap::defaults(), false, 1, false);
    CHECK(byAction(cmds, PaletteAction::SaveSession)->title == "Save session");
    CHECK(byAction(cmds, PaletteAction::CloseFloating)->title == "Close the open plugin window");
}

// Compensa la guarda de WS-145 («ningún texto visible dice snapshot»), que ya no ve los textos que pasan al catálogo:
// ningún valor de `es.json` contiene «snapshot», salvo los alias de búsqueda de la paleta (palabras no visibles).
TEST_CASE("ws306 h2 es.json: ningun texto dice snapshot salvo los alias de busqueda", "[ws306][i18n]")
{
    const fs::path root(BACKLINEDSP_SOURCE_ROOT);
    const std::set<std::string> allowed = {"app.palette.cueStep.alias", "app.palette.recallCue.alias"};
    for (const auto& key : allowed)
        CHECK(i18n::has(key));
    const auto text = readAll(root / "i18n/app/es.json");
    REQUIRE_FALSE(text.empty());
    // Una clave por línea: «  "clave": "valor",».
    const std::regex line(R"re(^\s*"([^"]+)":\s*"(.*)",?\s*$)re");
    std::istringstream in(text);
    int checked = 0;
    for (std::string l; std::getline(in, l);)
    {
        std::smatch m;
        if (!std::regex_match(l, m, line))
            continue;
        ++checked;
        std::string value = m[2];
        for (auto& c : value)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (allowed.count(m[1]) == 0)
        {
            INFO(m[1]);
            CHECK(value.find("snapshot") == std::string::npos);
        }
    }
    CHECK(checked > 500);
}
