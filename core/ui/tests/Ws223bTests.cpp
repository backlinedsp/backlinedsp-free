// WS-223 (b y c): lógica pura del centro de avisos («uno a la vez», orden de importancia) y del resumen de carga de la
// sesión (agrupar por carga, textos exactos, detalles en orden estable, «Copiar»). Sin JUCE. Nombres de TEST_CASE sólo
// ASCII.

#include "backlinedsp/ui/rack/LoadSummary.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
CenterNotice notice(const std::string& key, NoticeRank rank, const std::string& text = "t",
                    const std::string& action = {})
{
    return {key, rank, true, text, action};
}

LoadReport report(const std::string& name, int corrected, int missing, bool foreign = false)
{
    LoadReport r;
    r.sessionName = name;
    r.corrected = corrected;
    r.missing = missing;
    r.foreign = foreign;
    return r;
}
} // namespace

// ---- centro de avisos
// ---------------------------------------------------------------------------------------------------

// ---- resumen: textos exactos
// -------------------------------------------------------------------------------------------

TEST_CASE("ws223b summary: exact text of every variant, singular and plural", "[ws223][summary]")
{
    // Sólo correcciones.
    CHECK(summaryText(report("Prueba", 1, 0)) == "Al abrir «Prueba» se corrigió 1 cosa.");
    CHECK(summaryText(report("Prueba", 3, 0)) == "Al abrir «Prueba» se corrigieron 3 cosas.");
    // Sólo faltan.
    CHECK(summaryText(report("Prueba", 0, 1)) == "Al abrir «Prueba» falta 1 plugin.");
    CHECK(summaryText(report("Prueba", 0, 4)) == "Al abrir «Prueba» faltan 4 plugins.");
    // Ambos.
    CHECK(summaryText(report("Prueba", 3, 2)) == "Al abrir «Prueba» se corrigieron 3 cosas y faltan 2 plugins.");
    CHECK(summaryText(report("Prueba", 1, 1)) == "Al abrir «Prueba» se corrigió 1 cosa y falta 1 plugin.");
    // Con cosas de otra versión.
    CHECK(summaryText(report("Prueba", 3, 0, true)) ==
          "Al abrir «Prueba» se corrigieron 3 cosas y trae cosas de otra versión.");
    CHECK(summaryText(report("Prueba", 3, 2, true)) ==
          "Al abrir «Prueba» se corrigieron 3 cosas, faltan 2 plugins y trae cosas de otra versión.");
    CHECK(summaryText(report("Prueba", 0, 1, true)) ==
          "Al abrir «Prueba» falta 1 plugin y trae cosas de otra versión.");
    // Sólo otra versión.
    CHECK(summaryText(report("Prueba", 0, 0, true)) == "Al abrir «Prueba» hay cosas de otra versión.");
    CHECK(summaryText(report("", 0, 0, true)) == "Al abrir la sesión hay cosas de otra versión.");
    // Nada que contar: sin aviso.
    CHECK(summaryText(report("Prueba", 0, 0)).empty());
    // Sin nombre de sesión.
    CHECK(summaryText(report("", 2, 0)) == "Al abrir la sesión se corrigieron 2 cosas.");
    CHECK(detailsTitle(report("Prueba", 1, 0)) == "Al abrir «Prueba»");
}

// ---- resumen: agrupar por carga
// ----------------------------------------------------------------------------------------

TEST_CASE("ws223b tracker: one report per load, details in the stable order missing, corrected, other version",
          "[ws223][summary]")
{
    LoadTracker t;
    t.setSession("s1", "Prueba");
    // Llegan en otro orden: el listado los pone en el suyo.
    CHECK(t.onNotice(7, {"session.foreignDataKept", "La sesión trae 2 asignaciones de control de otra versión."}));
    CHECK(t.onNotice(7, {"session.inputGainClamped", "Voz (+18,0 dB → +12,0 dB)"}));
    CHECK(t.onNotice(7, {"session.danglingReference", "Guitarra: un envío apuntaba a un canal que no existe."}));
    t.setMissing({{"Comp bajo", "VST3"}});
    const auto& r = t.report();
    REQUIRE(r.lines.size() == 4);
    CHECK(r.missing == 1);
    CHECK(r.corrected == 2);
    CHECK(r.foreign);
    CHECK(r.lines[0].label == "FALTA");
    CHECK(r.lines[0].text == "Falta Comp bajo (VST3); se conservan su estado y sus parámetros");
    CHECK(r.lines[1].label == "CORREGIDO");
    CHECK(r.lines[1].text == "Voz (+18,0 dB → +12,0 dB)"); // el texto del motor, tal cual
    CHECK(r.lines[2].label == "DESCARTADO");               // la referencia que no existe se quita
    CHECK(r.lines[3].label == "OTRA VERSIÓN");
    CHECK(summaryText(r) == "Al abrir «Prueba» se corrigieron 2 cosas, falta 1 plugin y trae cosas de otra versión.");
    CHECK(t.serial() == 1);
}

TEST_CASE("ws223b outcome: each engine load code is labelled by what the engine did with it", "[ws223][summary]")
{
    // Los siete avisos del motor real con la sesión de prueba (Ws223bRealTests): 2 conservados, 1 + 1 corregidos y 2
    // descartados; el séptimo es de otra versión.
    CHECK(outcomeOf("session.unknownBusRole") == DetailKind::Kept);
    CHECK(outcomeOf("session.unknownChannelKind") == DetailKind::Kept);
    CHECK(outcomeOf("session.inputGainClamped") == DetailKind::Corrected);
    CHECK(outcomeOf("session.unknownScope") == DetailKind::Corrected);
    CHECK(outcomeOf("session.danglingReference") == DetailKind::Discarded);
    CHECK(outcomeOf("session.gainOutOfRange") == DetailKind::Corrected);
    CHECK(outcomeOf("session.chainOutGainRetired") == DetailKind::Discarded);
    CHECK(outcomeOf("session.algoQueNoExiste") == DetailKind::Corrected); // desconocido: el texto de siempre
    LoadTracker t;
    t.setSession("s1", "Prueba");
    t.onNotice(1, {"session.unknownBusRole", "a"});
    t.onNotice(1, {"session.unknownChannelKind", "b"});
    t.onNotice(1, {"session.inputGainClamped", "c"});
    t.onNotice(1, {"session.unknownScope", "d"});
    t.onNotice(1, {"session.danglingReference", "e"});
    t.onNotice(1, {"session.danglingReference", "f"});
    t.onNotice(1, {"session.foreignDataKept", "g"});
    const auto& r = t.report();
    REQUIRE(r.lines.size() == 7);
    const char* expected[] = {"CONSERVADO", "CONSERVADO", "CORREGIDO",   "CORREGIDO",
                              "DESCARTADO", "DESCARTADO", "OTRA VERSIÓN"};
    for (std::size_t i = 0; i < 7; ++i)
        CHECK(r.lines[i].label == expected[i]);
    CHECK(r.corrected == 6); // el resumen sigue diciendo «se corrigieron N cosas» con todas
    CHECK(summaryText(r) == "Al abrir «Prueba» se corrigieron 6 cosas y trae cosas de otra versión.");
}

TEST_CASE("ws223b tracker: a reconnection redelivering the same notices does not repeat them", "[ws223][summary]")
{
    LoadTracker t;
    t.setSession("s1", "Prueba");
    REQUIRE(t.onNotice(3, {"session.gainOutOfRange", "ch1: ganancia fuera de rango"}));
    REQUIRE(
        t.onNotice(3, {"session.gainOutOfRange", "ch2: ganancia fuera de rango"})); // otro texto, mismo código: cuenta
    const auto before = t.report().corrected;
    CHECK(before == 2);
    // El motor se los reenvía a la conexión nueva.
    CHECK_FALSE(t.onNotice(3, {"session.gainOutOfRange", "ch1: ganancia fuera de rango"}));
    CHECK_FALSE(t.onNotice(3, {"session.gainOutOfRange", "ch2: ganancia fuera de rango"}));
    CHECK(t.report().corrected == 2);
    CHECK(t.serial() == 1);                                                          // la misma carga
    CHECK_FALSE(t.onNotice(2, {"session.gainOutOfRange", "de una carga anterior"})); // atrasado
    CHECK_FALSE(t.onNotice(0, {"plugin.latencyDiffers", "no es de carga"}));
}

TEST_CASE("ws223b tracker: another load replaces the report, with or without notices", "[ws223][summary]")
{
    LoadTracker t;
    t.setSession("s1", "Prueba");
    t.onNotice(3, {"session.gainOutOfRange", "uno"});
    REQUIRE(t.report().corrected == 1);
    const auto first = t.serial();

    // Otra carga de otra sesión: sus avisos llegan ANTES que su estado (el motor notifica y luego publica).
    t.onNotice(4, {"session.invalidSendTarget", "otro"});
    CHECK(t.serial() == first + 1);
    CHECK(t.report().corrected == 1); // sólo el de la carga nueva
    t.setSession("s2", "Otra");       // y su estado no abre una carga más
    CHECK(t.serial() == first + 1);
    CHECK(t.report().corrected == 1);
    CHECK(t.report().sessionName == "Otra");

    // Una sesión nueva sin avisos: el informe se vacía.
    t.setSession("s3", "Sin título");
    CHECK(t.serial() == first + 2);
    CHECK(t.report().lines.empty());
    CHECK(summaryText(t.report()).empty()); // nada que contar: sin aviso
}

TEST_CASE("ws223b tracker: the first session seen is load 1 and renaming the same session is not a new load",
          "[ws223][summary]")
{
    LoadTracker t;
    CHECK(t.serial() == 0);
    t.setSession("s1", "Prueba");
    CHECK(t.serial() == 1);
    t.setSession("s1", "Prueba renombrada");
    CHECK(t.serial() == 1);
    CHECK(t.report().sessionName == "Prueba renombrada");
    // Avisos de la carga 1 llegados antes que el estado (arranque con una sesión).
    LoadTracker early;
    early.onNotice(1, {"session.gainOutOfRange", "x"});
    early.setSession("s1", "Arranque");
    CHECK(early.serial() == 1);
    CHECK(early.report().corrected == 1);
}

TEST_CASE("ws223b copy: the listing as text with the session name, the date and one line per notice",
          "[ws223][summary]")
{
    LoadTracker t;
    t.setSession("s1", "Prueba");
    t.onNotice(1, {"session.gainOutOfRange", "Voz: ganancia corregida"});
    t.onNotice(1, {"session.foreignDataKept", "Trae cosas de otra versión"});
    t.setMissing({{"EQ bajo", "CLAP"}});
    const auto text = copyText(t.report(), "2026-11-19 19:53");
    CHECK(text == "Al abrir «Prueba» · 2026-11-19 19:53\n"
                  "FALTA: Falta EQ bajo (CLAP); se conservan su estado y sus parámetros\n"
                  "CORREGIDO: Voz: ganancia corregida\n"
                  "OTRA VERSIÓN: Trae cosas de otra versión\n");
}

TEST_CASE("ws223b palette: Avisos de carga only appears when the load gave something to list, also in SHOW",
          "[ws223][summary][palette]")
{
    RackState state;
    const auto keys = KeyMap::defaults();
    const auto count = [](const std::vector<PaletteCommand>& commands)
    {
        int n = 0;
        for (const auto& c : commands)
            if (c.action == PaletteAction::OpenLoadNotices)
            {
                ++n;
                CHECK(c.title == "Avisos de carga…");
            }
        return n;
    };
    CHECK(count(buildPaletteCommands(state, true, keys, false, 0, false)) == 0); // sin avisos: no se ofrece
    CHECK(count(buildPaletteCommands(state, true, keys, false, 0, true)) == 1);
    CHECK(count(buildPaletteCommands(state, true, keys)) == 0); // por defecto, como antes
    state.showMode = true;                                      // sólo lee: vale con SHOW
    CHECK(count(buildPaletteCommands(state, true, keys, false, 0, true)) == 1);
    // Se encuentra buscando «avisos» o «detalles».
    const auto all = buildPaletteCommands(state, true, keys, false, 0, true);
    CHECK(count(filterPaletteCommands(all, "avisos")) == 1);
    CHECK(count(filterPaletteCommands(all, "detalles")) == 1);
}

TEST_CASE("ws223b summary: an Error-level load notice is not a correction: it is counted apart and listed first",
          "[ws223][summary]")
{
    LoadTracker t;
    t.setSession("s1", "Prueba");
    t.onNotice(1, {"session.gainOutOfRange", "Voz: ganancia corregida", false});
    t.onNotice(1, {"session.unreadable", "Cue 3: no se pudo leer y se ha descartado", true});
    t.onNotice(1, {"session.foreignDataKept", "Trae cosas de otra versión", false});
    t.setMissing({{"EQ bajo", "CLAP"}});
    const auto& r = t.report();
    CHECK(r.errors == 1);
    CHECK(r.corrected == 1); // el error NO suma aquí
    CHECK(r.missing == 1);
    REQUIRE(r.lines.size() == 4);
    CHECK(r.lines[0].label == "ERROR"); // el primero
    CHECK(r.lines[0].text == "Cue 3: no se pudo leer y se ha descartado");
    CHECK(r.lines[1].label == "FALTA");
    CHECK(r.lines[2].label == "CORREGIDO");
    CHECK(r.lines[3].label == "OTRA VERSIÓN");
    CHECK(summaryText(r) ==
          "Al abrir «Prueba» se corrigió 1 cosa, falta 1 plugin, hay 1 error y trae cosas de otra versión.");
    CHECK(copyText(r, "2026-11-19 19:53") == "Al abrir «Prueba» · 2026-11-19 19:53\n"
                                             "ERROR: Cue 3: no se pudo leer y se ha descartado\n"
                                             "FALTA: Falta EQ bajo (CLAP); se conservan su estado y sus parámetros\n"
                                             "CORREGIDO: Voz: ganancia corregida\n"
                                             "OTRA VERSIÓN: Trae cosas de otra versión\n");

    // Variantes del resumen con errores.
    LoadTracker only;
    only.setSession("s1", "Prueba");
    only.onNotice(1, {"session.unreadable", "uno", true});
    CHECK(summaryText(only.report()) == "Al abrir «Prueba» hay 1 error.");
    only.onNotice(1, {"session.unreadable", "dos", true});
    CHECK(summaryText(only.report()) == "Al abrir «Prueba» hay 2 errores.");
    only.onNotice(1, {"session.gainOutOfRange", "tres", false});
    CHECK(summaryText(only.report()) == "Al abrir «Prueba» se corrigió 1 cosa y hay 2 errores.");
    // Una reentrega del mismo error no lo cuenta dos veces.
    CHECK_FALSE(only.onNotice(1, {"session.unreadable", "uno", true}));
    CHECK(only.report().errors == 2);
}
