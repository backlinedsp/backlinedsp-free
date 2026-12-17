// WS-321: glosario de la interfaz, parte 1 (inglés). Los términos del mercado del audio (glosario del proyecto, §4.1)
// quedan en el catálogo `en`: una muestra por grupo G1…G14 fijada letra a letra; el español de esas mismas claves no
// cambia; y «Salir» / «Exit» / «Quit BacklineDSP» del menú Archivo salen de una clave por plataforma. Lógica pura (sin
// JUCE). Cada test fija el idioma él mismo y el guardián lo restaura. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

namespace i18n = backlinedsp::i18n;
using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct LanguageGuard
{
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

/// Texto de la entrada «Salir» del menú Archivo (la que lleva la orden Quit) en la plataforma pedida.
std::string quitLabel(bool mac)
{
    RackState state;
    MenuExtras extras;
    extras.mac = mac;
    const auto menus = buildMenus(state, true, KeyMap::defaults(), extras);
    REQUIRE_FALSE(menus.empty());
    for (const auto& item : menus[0].items)
        if (item.command == MenuCommand::Quit)
            return item.label;
    FAIL("el menu Archivo no tiene la orden Quit");
    return {};
}
} // namespace

TEST_CASE("ws321 en: una muestra por grupo del glosario (G1 a G14) en ingles", "[ws321][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    // G1: la tecla que dispara un cue es «Hotkey»; una tecla física sigue siendo «key».
    CHECK(i18n::tr("app.cues.key.button", {{"key", "F5"}}) == "Hotkey: F5");
    CHECK(i18n::tr("app.cues.key.none") == "No hotkey");
    CHECK(i18n::tr("app.cues.key.press") == "Press a key\xE2\x80\xA6");
    CHECK(i18n::tr("app.mapping.source.key") == "Hotkey");
    CHECK(i18n::tr("app.cues.status.keyRemoved") == "Hotkey removed");
    // G2: MIDI Learn.
    CHECK(i18n::tr("app.mapping.cancelLearn") == "Cancel MIDI Learn");
    CHECK(i18n::tr("app.settings.midi.learn.running") == "MIDI Learn in progress (30 s at most).");
    // G3: recall safe.
    CHECK(i18n::tr("app.cues.recall.help").find("recall safe (protecting channels or plugins from recall)") !=
          std::string::npos);
    // G4: «key» en minúscula dentro de una frase (el rótulo KEY del puerto no cambia).
    CHECK(i18n::tr("app.channels.remove.keys_one", {{"count", 1}, {"names", "Voz"}}) ==
          "1 key cable from Voz will be removed.");
    CHECK(i18n::tr("app.channels.remove.keys_other", {{"count", 2}, {"names", "Voz"}}) ==
          "2 key cables from Voz will be removed.");
    // G5: connection.
    CHECK(i18n::tr("app.pairing.unlinked.status") == "No connection to the engine.");
    CHECK(i18n::tr("app.shell.menuItem.reason.noLink") == "no connection");
    // G6: la fuente OSC del Mapping.
    CHECK(i18n::tr("app.mapping.source.remote") == "OSC");
    // G7: CPU overload.
    CHECK(i18n::tr("app.cuts.kind.overload") == "CPU overload");
    CHECK(i18n::tr("app.cuts.cause.overload") == "CPU overload");
    // G8: round-trip latency.
    CHECK(i18n::tr("app.io.loopback.button") == "Measure round-trip latency");
    CHECK(i18n::tr("app.io.status.measuring") == "Measuring the round-trip latency\xE2\x80\xA6");
    // G9, G10.
    CHECK(i18n::tr("app.io.key.openTime") == "Device open time");
    CHECK(i18n::tr("app.shell.engine.relaunch") == "Restart engine");
    // G11: SOLO IN PLACE.
    CHECK(i18n::tr("app.plugin.listen.chip.pa.one", {{"channel", "Voz"}}) == "SOLO IN PLACE \xC2\xB7 Voz");
    CHECK(i18n::tr("app.plugin.listen.chip.pa.many_other", {{"shown", "99+"}}) ==
          "SOLO IN PLACE \xC2\xB7 99+ channels");
    // G12, G13, G14.
    CHECK(i18n::tr("app.chain.latency.label.route", {{"name", "Voz"}}) == "Latency to Voz");
    CHECK(i18n::tr("app.library.button.chooseStay") == "Add and continue");
    CHECK(i18n::tr("app.shell.mode.unavailable") == "Coming soon");
}

TEST_CASE("ws321 es: el espanol de las claves del glosario no cambia", "[ws321][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("es"));
    CHECK(i18n::tr("app.cues.key.none") == "Sin tecla");
    CHECK(i18n::tr("app.mapping.source.remote") == "OSC");
    CHECK(i18n::tr("app.cuts.kind.overload") == "Sobrecarga de CPU");
    CHECK(i18n::tr("app.shell.engine.relaunch") == "Reiniciar motor");
    CHECK(i18n::tr("app.io.key.openTime") == "Tiempo de apertura");
    CHECK(i18n::tr("app.shell.mode.unavailable") == "Pr\xC3\xB3xima versi\xC3\xB3n");
}

TEST_CASE("ws321 salir: una clave por plataforma, Exit y Quit BacklineDSP en ingles y Salir en espanol",
          "[ws321][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(i18n::tr("app.shell.menuItem.file.quit.pc") == "Exit");
    CHECK(i18n::tr("app.shell.menuItem.file.quit.mac") == "Quit BacklineDSP");
    CHECK(quitLabel(false) == "Exit");
    CHECK(quitLabel(true) == "Quit BacklineDSP");

    REQUIRE(i18n::setLanguage("es"));
    // El cambio a «Salir de BacklineDSP» en macOS espera al dueño: las dos claves conservan el texto de siempre.
    CHECK(i18n::tr("app.shell.menuItem.file.quit.pc") == "Salir");
    CHECK(i18n::tr("app.shell.menuItem.file.quit.mac") == "Salir");
    CHECK(quitLabel(false) == "Salir");
    CHECK(quitLabel(true) == "Salir");
}
