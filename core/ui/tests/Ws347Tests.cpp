// WS-347: nombres por defecto que crea la interfaz, nombre de la sesión sin título y decisión del aviso del editor por
// el código del motor. Lógica pura. Lo del español es lo de siempre, carácter a carácter; hay UN solo test de idioma
// (inglés) con una muestra de cada cosa. Nombres de TEST_CASE sólo ASCII.
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/PluginScreenState.h"
#include "backlinedsp/ui/rack/SessionLogic.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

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

RackState stateWithChannels(std::initializer_list<const char*> names)
{
    RackState state;
    std::uint32_t id = 1;
    for (const auto* name : names)
    {
        ChannelView c;
        c.id = ChannelId{id++};
        c.name = name;
        state.channels.push_back(c);
    }
    return state;
}

/// Sesión nueva sin ruta tal como la publica el motor: «Sin título», sin archivo, con cambios y recuperada.
RackState untitledState()
{
    RackState state;
    state.showName = "Sin t\xC3\xADtulo";
    state.sessionPath.clear();
    state.sessionDirty = true;
    state.sessionRecovered = true;
    return state;
}
} // namespace

TEST_CASE("ws347 es: nombres por defecto y sesion sin titulo no cambian en espanol", "[ws347][i18n]")
{
    LanguageGuard guard;
    // «Canal N» y «Bus N»: el número es el siguiente libre.
    CHECK(planAdd(RackState{}, false).name == "Canal 1");
    CHECK(planAdd(stateWithChannels({"Canal 2", "Voz"}), false).name == "Canal 3");
    CHECK(planAdd(RackState{}, true).name == "Bus 1");
    // «Grupo N».
    CHECK(proposedGroupName(RackState{}) == "Grupo 1");
    // Plantilla: nombre sugerido sin canal y nombre de archivo de reserva.
    TemplateStore store;
    CHECK(store.suggestName("", "2026-12-12") == "Canal \xC2\xB7 2026-12-12");
    CHECK(store.suggestName("Voz", "2026-12-12") == "Voz \xC2\xB7 2026-12-12");

    // Sesión sin título: sólo el literal del motor SIN ruta se traduce; el nombre de un archivo guardado, nunca.
    const std::string untitled = "Sin t\xC3\xADtulo";
    CHECK(sessionLabel(shownSessionName(untitled, ""), false) == untitled);
    CHECK(shownSessionName(untitled, "C:/sesiones/" + untitled + ".backline") == untitled);
    CHECK(shownSessionName("Gira otono", "") == "Gira otono");
    CHECK(shownSessionName("", "") == "");

    // Cerrar una sesión nueva sin guardar: sin nombre (el literal del motor no sale como nombre) y «Guardar como»
    // propone «Sin título.backline».
    CloseInputs close;
    close.dirty = true;
    close.hasPath = false;
    close.sessionName = shownSessionName(untitled, "");
    CHECK(describeClose(close).detail.find("Sin t\xC3\xADtulo") == std::string::npos);
    CHECK(defaultSessionFilePath("/d", i18n::tr("app.shell.session.untitled")) ==
          "/d/BacklineDSP/Sin t\xC3\xADtulo.backline");
    CHECK(i18n::tr("app.default.newChannel") == "Canal nuevo");

    // Textos con el nombre dentro de la frase: el español es el de siempre, con «Sin título» entre comillas.
    CHECK(displaySessionName(untitled, "") == untitled);
    CHECK(displaySessionName(untitled, "C:/s/x.backline") == untitled);
    CHECK(displaySessionName("Gira otono", "") == "Gira otono");
    CHECK(displaySessionName("", "") == "");
    const auto st = untitledState();
    CHECK(describeRecovery(st, "").text ==
          "Se han recuperado los cambios sin guardar de \xC2\xABSin t\xC3\xADtulo\xC2\xBB.");
    const auto ctx = sessionContextOf(st, true);
    CHECK(describeUnsavedForSession(ctx, SessionRequestKind::New).title ==
          "\xC2\xBFGuardar los cambios de \xC2\xABSin t\xC3\xADtulo\xC2\xBB antes de crear una sesi\xC3\xB3n nueva?");
    CHECK(describeRevertConfirm(ctx).detail.rfind("\xC2\xABSin t\xC3\xADtulo\xC2\xBB no se lleg\xC3\xB3 a guardar",
                                                  0) == 0);
    CloseInputs unsaved;
    unsaved.dirty = true;
    unsaved.hasPath = false;
    unsaved.sessionName = displaySessionName(untitled, "");
    CHECK(describeClose(unsaved).detail == "\xC2\xABSin t\xC3\xADtulo\xC2\xBB tiene cambios sin guardar. A\xC3\xBAn no "
                                           "tiene archivo: te pedir\xC3\xA1 el nombre y la carpeta.");
    // Un código que no figura en la lista no cambia el español: cae a la heurística de prefijos.
    CHECK(
        editorUnavailableText(true, "El motor de audio no est\xC3\xA1 listo para medir", "engine.busy.loopbackNotReady")
            .rfind("El motor de audio no est\xC3\xA1 listo para medir.", 0) == 0);

    // Editor que no abre: con código se decide por él; sin código (motor anterior) manda la heurística de siempre.
    const auto full = editorUnavailableText(true, "No se pudo crear el editor de pl3", "plugin.noEditor.createFailed");
    CHECK(full == "No se pudo crear el editor de pl3. Sigue disponible la interfaz gen\xC3\xA9rica.");
    CHECK(editorUnavailableText(true, "No se pudo crear el editor de pl3") == full);
    const auto notOpen = editorUnavailableText(true, "El editor de pl3 no est\xC3\xA1 abierto: usa editor.open",
                                               "plugin.noEditor.notOpen");
    CHECK(notOpen.rfind("El motor no pudo abrir el editor: ", 0) == 0);
    CHECK(editorUnavailableText(true, "El plugin pl3 no tiene editor", "plugin.noEditor.noEditor")
              .find("El motor no pudo") == std::string::npos);
}

TEST_CASE("ws347 en: muestra en ingles de nombres por defecto, sesion sin titulo y aviso del editor", "[ws347][i18n]")
{
    LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    CHECK(planAdd(RackState{}, false).name == "Channel 1");
    CHECK(planAdd(RackState{}, true).name == "Bus 1");
    CHECK(proposedGroupName(RackState{}) == "Group 1");
    TemplateStore store;
    CHECK(store.suggestName("", "2026-12-12") == "Channel \xC2\xB7 2026-12-12");
    // El literal del motor sin ruta sale en inglés; con ruta, el nombre del usuario queda como está.
    const std::string untitled = "Sin t\xC3\xADtulo";
    CHECK(sessionLabel(shownSessionName(untitled, ""), false) == "Untitled");
    CHECK(shownSessionName(untitled, "C:/sessions/" + untitled + ".backline") == untitled);
    CloseInputs close;
    close.dirty = true;
    close.hasPath = false;
    close.sessionName = shownSessionName(untitled, "");
    CloseInputs unsaved = close;
    const auto closeText = describeClose(close).detail;
    CHECK(closeText.find("Sin t\xC3\xADtulo") == std::string::npos);
    CHECK(closeText.find("Untitled") == std::string::npos); // sin nombre: «The session has unsaved changes…»
    CHECK(defaultSessionFilePath("/d", i18n::tr("app.shell.session.untitled")) == "/d/BacklineDSP/Untitled.backline");
    // Nombre dentro de la frase (recuperar, cambios sin guardar, volver, cerrar): «Untitled», nunca el literal español.
    CHECK(displaySessionName(untitled, "") == "Untitled");
    CHECK(displaySessionName(untitled, "C:/s/x.backline") == untitled);
    const auto st = untitledState();
    const auto ctx = sessionContextOf(st, true);
    unsaved.sessionName = displaySessionName(untitled, "");
    const std::string texts[] = {describeRecovery(st, "").text,
                                 describeUnsavedForSession(ctx, SessionRequestKind::New).title,
                                 describeRevertConfirm(ctx).detail, describeClose(unsaved).detail};
    for (const auto& text : texts)
    {
        CHECK(text.find("Untitled") != std::string::npos);
        CHECK(text.find("Sin t\xC3\xADtulo") == std::string::npos);
    }
    // El texto del motor ya es una frase: no se le antepone «The engine couldn't open the editor:» (se decide por el
    // código).
    const auto text =
        editorUnavailableText(true, "Couldn't create the editor for plugin pl3", "plugin.noEditor.createFailed");
    CHECK(text == "Couldn't create the editor for plugin pl3. The generic interface is still available.");
}
