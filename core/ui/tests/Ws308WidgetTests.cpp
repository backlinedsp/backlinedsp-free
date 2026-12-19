// WS-308: ramas de error de las plantillas de canal y de «Copiar cadena a…» (RackTemplates.cpp), con widgets JUCE sin
// ventana dentro de AppShell sobre el motor simulado. Cada test fija el idioma él mismo y lo devuelve a `es`; el
// español sale carácter a carácter y, además, igual que el valor de la clave. Sin diálogos ni ventanas del sistema.
// Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "Ws087Support.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>

using namespace chain_test;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct LanguageGuard
{
    ~LanguageGuard()
    {
        backlinedsp::i18n::resetForTests();
    }
};

struct Rig
{
    ws087::TempDir tmp;
    std::unique_ptr<MockEngine> engine;
    AppShell shell;
    juce::uint32 now = 1000;

    static AppShellOptions options()
    {
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        return o;
    }

    /// `withLibrary = false`: sin biblioteca de plugins no hay almacén de plantillas («aún no están conectadas»).
    static std::unique_ptr<MockEngine> engineWith(bool unnamedChannel3)
    {
        auto session = makeSession();
        if (unnamedChannel3)
            session.channels.at(2).name.clear(); // el canal 3 sin nombre
        return std::make_unique<MockEngine>(session, EditionLimits::unlimited());
    }

    explicit Rig(bool withLibrary = true, bool unnamedChannel3 = false)
        : engine(engineWith(unnamedChannel3)), shell(*engine, options())
    {
        shell.setSize(1366, 820);
        if (withLibrary)
            shell.rack().setPluginLibrary(engine.get(), tmp.path / "datos");
        shell.refresh(now);
    }

    void tick()
    {
        now += 100;
        shell.refresh(now);
    }
    RackView& rack()
    {
        return shell.rack();
    }
    std::string status()
    {
        return alertsprobe::rackNotices(rack()).lastAny();
    }
    /// ¿Salió en la línea de motivo? (los errores sí).
    bool statusShown()
    {
        return alertsprobe::rackNotices(rack()).lastWasShown();
    }
};

/// El texto del catálogo en el idioma activo.
std::string catalog(std::string_view key)
{
    return backlinedsp::i18n::tr(key);
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws308 templates: sin almacen de plantillas guardar y aplicar dicen que no estan conectadas",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    Rig rig(false);
    CHECK_FALSE(rig.rack().beginSaveTemplate(ch(1)));
    CHECK(rig.status() == "Las plantillas a\xC3\xBAn no est\xC3\xA1n conectadas");
    CHECK(rig.status() == catalog("app.templates.notConnected"));
    CHECK(rig.statusShown());

    CHECK_FALSE(rig.rack().beginApplyTemplate("Voz base", ch(1)));
    CHECK(rig.status() == "Las plantillas a\xC3\xBAn no est\xC3\xA1n conectadas");
    CHECK(rig.statusShown());
}

TEST_CASE_METHOD(JuceFixture, "ws308 templates: aplicar una plantilla que ya no existe lo dice",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    Rig rig;
    CHECK_FALSE(rig.rack().beginApplyTemplate("No existe", ch(2)));
    CHECK(rig.status() == "Esa plantilla ya no existe");
    CHECK(rig.status() == catalog("app.templates.result.notFound"));
    CHECK(rig.statusShown());
    CHECK_FALSE(rig.rack().templateFlowActive());
}

TEST_CASE_METHOD(JuceFixture, "ws308 templates: copiar la cadena desde un canal que no existe o sin plugins lo dice",
                 "[ws308][widgets][copy]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    Rig rig;
    CHECK_FALSE(rig.rack().beginCopyChain(ch(99), ch(1)));
    CHECK(rig.status() == "Elemento no encontrado");
    CHECK(rig.status() == catalog("app.templates.itemNotFound"));
    CHECK(rig.statusShown());
    CHECK_FALSE(rig.rack().templateFlowActive());

    // ch4 no tiene plugins: el menú del canal ofrece copiar, y al elegirlo avisa en vez de abrir la lista de destinos.
    REQUIRE(rig.rack().runAction("chmenu:ch4") == "ok");
    rig.rack().chooseChannelMenuEntry("copy-chain");
    CHECK(rig.status() == "El canal no tiene plugins que copiar");
    CHECK(rig.status() == catalog("app.templates.copy.noPlugins"));
    CHECK(rig.statusShown());
    CHECK_FALSE(rig.rack().channelMenuOpen());
}

TEST_CASE_METHOD(JuceFixture, "ws308 templates: guardar un canal sin plugins no abre el panel y lo dice",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    Rig rig;
    CHECK_FALSE(rig.rack().beginSaveTemplate(ch(4)));
    CHECK(rig.status() == "El canal no tiene plugins que guardar");
    CHECK(rig.status() == catalog("app.templates.save.noPlugins"));
    CHECK(rig.statusShown());
    CHECK((rig.rack().templateEntryPanel() == nullptr || !rig.rack().templateEntryPanel()->isOpen()));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws308 templates: el panel de guardar rechaza con motivo si el canal se vacio o no hay carpeta",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    {
        // El canal pierde sus plugins con el panel abierto.
        Rig rig;
        REQUIRE(rig.rack().runAction("tplopen:ch1") == "ok");
        auto* entry = rig.rack().templateEntryPanel();
        REQUIRE(entry != nullptr);
        std::vector<PluginId> ids;
        if (const auto* c = viewOf(rig.engine->state(), ch(1)))
            for (const auto& s : c->slots)
                ids.push_back(s.id);
        REQUIRE_FALSE(ids.empty());
        for (const auto id : ids)
            REQUIRE(rig.engine->removePlugin(id) == CommandResult::Ok);
        rig.tick();
        entry->setName("Voz vacia");
        CHECK_FALSE(entry->submit());
        CHECK(entry->isOpen()); // el panel sigue abierto con el motivo
        CHECK(entry->error().toStdString() == "El canal ya no tiene plugins");
        CHECK(entry->error().toStdString() == catalog("app.templates.save.channelEmpty"));
    }
    {
        // La carpeta de plantillas no se puede crear (ya hay un archivo con ese nombre).
        Rig rig;
        REQUIRE(rig.rack().templateStore() != nullptr);
        const auto folder = rig.rack().templateStore()->folder();
        std::error_code ec;
        fs::remove_all(folder, ec); // dentro de la carpeta temporal del test
        fs::create_directories(folder.parent_path(), ec);
        {
            std::ofstream file(folder, std::ios::binary);
            file << "no es una carpeta";
        }
        REQUIRE(fs::is_regular_file(folder));
        REQUIRE(rig.rack().runAction("tplopen:ch1") == "ok");
        auto* entry = rig.rack().templateEntryPanel();
        REQUIRE(entry != nullptr);
        entry->setName("Sin carpeta");
        CHECK_FALSE(entry->submit());
        CHECK(entry->error().toStdString() == "No se pudo crear la carpeta de plantillas");
        CHECK(entry->error().toStdString() == catalog("app.templates.save.folderFailed"));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws308 templates: en ingles los mismos errores salen del catalogo y sin espanol",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    Rig rig;
    CHECK_FALSE(rig.rack().beginApplyTemplate("No existe", ch(2)));
    CHECK(rig.status() == catalog("app.templates.result.notFound"));
    CHECK(rig.status().find("plantilla") == std::string::npos); // una sola comprobación de inglés: lee el catálogo
    CHECK_FALSE(rig.rack().beginCopyChain(ch(99), ch(1)));
    CHECK(rig.status() == catalog("app.templates.itemNotFound"));
    CHECK_FALSE(rig.rack().beginSaveTemplate(ch(4)));
    CHECK(rig.status() == catalog("app.templates.save.noPlugins"));
}

// ---------------------------------------------------------------------------------------------------------------------
// Restos de X5: piezas por separado en lugar de recortes sobre texto traducido
// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("ws308 x5 es: la linea de latencia da rotulo, valor y aclaracion por separado y la frase no cambia",
          "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    ChainState st;
    st.valid = true;
    st.totalLatencyMs = 2.7f;
    st.latencyFromEngine = true;
    auto line = routeLatencyLine(st, NodeId{});
    CHECK(line.label == "Latencia del canal");
    CHECK(line.colon == ":");
    CHECK(line.value == "2,7 ms");
    CHECK(line.note == "(motor)");
    CHECK(line.text() == "Latencia del canal: 2,7 ms (motor)");
    CHECK(routeLatencyText(st, NodeId{}) == line.text());

    st.compensationMs = 1.4f;
    line = routeLatencyLine(st, NodeId{});
    CHECK(line.note == "(motor), PDC +1,4 ms");
    CHECK(line.text() == "Latencia del canal: 2,7 ms (motor), PDC +1,4 ms");

    st.latencyFromEngine = false;
    st.compensationMs = 0.0f;
    CHECK(routeLatencyLine(st, NodeId{}).text() == "Latencia del canal: 2,7 ms (estimada)");

    st.pathLatencyKnown = false;
    st.totalLatencyMs = 0.0f;
    line = routeLatencyLine(st, NodeId{});
    CHECK(line.value == "sin dato del motor");
    CHECK(line.note.empty());
    CHECK(line.text() == "Latencia del canal: sin dato del motor");
}

TEST_CASE("ws308 x5 en: la linea de latencia sale del catalogo, sin espanol", "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    ChainState st;
    st.valid = true;
    st.totalLatencyMs = 2.7f;
    st.latencyFromEngine = true;
    const auto line = routeLatencyLine(st, NodeId{});
    CHECK(line.label == catalog("app.chain.latency.label.channel"));
    CHECK(line.note == catalog("app.chain.latency.qualifier.engine"));
    CHECK(line.text() == "Channel latency: 2.7 ms (engine)"); // la única comprobación exacta de inglés de este caso
}

TEST_CASE("ws308 x5 es: el selector de la Entrada ofrece la forma completa y la corta, cada una de su clave",
          "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    ChainNodeView input;
    input.kind = ChainNodeKind::Input;
    CHECK(inputSelectorForms(input) == std::vector<std::string>{"Entrada"}); // sin dato
    input.badge = "Ent 3 \xC2\xB7 no disponible";
    input.badgeShort = "Ent 3";
    CHECK(inputSelectorForms(input) == std::vector<std::string>{"Ent 3 \xC2\xB7 no disponible", "Ent 3"});
    input.badge = "Ent 2";
    input.badgeShort = "Ent 2";
    CHECK(inputSelectorForms(input) == std::vector<std::string>{"Ent 2"});
}

TEST_CASE_METHOD(JuceFixture,
                 "ws308 x5 widget: la celda del selector pinta la primera forma que cabe y nunca queda vacia",
                 "[ws308][widgets]")
{
    ModulePatchCell cell;
    cell.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    const auto full = juce::String::fromUTF8("Ent 3 \xC2\xB7 no disponible");
    cell.setPortForms({full, "Ent 3"});
    cell.setSize(400, 44);
    CHECK(cell.displayText() == full);
    cell.setSize(90, 44); // la forma completa no cabe: se pinta la corta, entera y sin «…»
    CHECK(cell.displayText() == "Ent 3");
    cell.setSize(34, 44); // ni la corta: ajuste por caracteres, con «…», nunca vacío
    const auto tiny = cell.displayText();
    CHECK(tiny.isNotEmpty());
    CHECK(tiny.endsWith(juce::String::fromUTF8("\xE2\x80\xA6")));
    CHECK(juce::String("Ent 3").startsWith(tiny.dropLastCharacters(1)));
}

TEST_CASE("ws308 x5 es: un motivo del catalogo no pierde su punto y el del motor si", "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    const std::string path = "C:/a/Gira.backline";
    // Mensaje del motor: pierde el punto final para que cierre la plantilla.
    CHECK(textOpenFailed(path, "archivo da\xC3\xB1"
                               "ado.") == "No se pudo abrir \xC2\xAB"
                                          "Gira\xC2\xBB: archivo da\xC3\xB1"
                                          "ado.");
    // Motivo del catálogo: se pone tal cual. Los reales (`describeResult`, `reasonNoLink`) no acaban en punto, así que
    // la frase sale igual que en HEAD (donde pasaban por `withoutFinalDot` sin efecto). Un motivo así con punto no
    // existe.
    CHECK(textOpenFailed(path, SessionReason::catalog("Bloqueado por modo show")) ==
          "No se pudo abrir \xC2\xAB"
          "Gira\xC2\xBB: Bloqueado por modo show.");
    CHECK(textSaveFailed("Gira", SessionReason::catalog("no hay conexi\xC3\xB3n con el motor")) ==
          "No se pudo guardar \xC2\xAB"
          "Gira\xC2\xBB: no hay conexi\xC3\xB3n con el motor.");
    CHECK(textSessionActionFailed(SessionRequestKind::New, SessionReason::catalog("")) ==
          textSessionActionFailed(SessionRequestKind::New, ""));
}

TEST_CASE("ws308 x5 es: los avisos de copiar y mover usan el atajo de deshacer de la plataforma", "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    const KeyChord undo{letterKey('Z'), true, false, false};
    const auto pc = keyChordLabel(undo, false);
    const auto mac = keyChordLabel(undo, true);
    CHECK(pc == "Ctrl+Z");
    CHECK(mac == "Cmd+Z");
    CHECK(backlinedsp::i18n::tr("app.rack.toast.copiedUndo", {{"shortcut", std::string_view(pc)}}) ==
          "Plugin copiado. Ctrl+Z lo deshace");
    CHECK(backlinedsp::i18n::tr("app.rack.toast.movedUndo", {{"shortcut", std::string_view(pc)}}) ==
          "Plugin movido. Ctrl+Z lo deshace");
    CHECK(backlinedsp::i18n::tr("app.rack.toast.movedUndo", {{"shortcut", std::string_view(mac)}}) ==
          "Plugin movido. Cmd+Z lo deshace");
}

TEST_CASE("ws308 x5 es: los textos con un numero delante del sustantivo usan el marcador count", "[ws308][i18n]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("es"));
    using backlinedsp::i18n::tr;
    CHECK(tr("app.io.buffer.samples", {{"count", 256}}) == "256 muestras");
    CHECK(tr("app.io.buffer.samplesMs", {{"count", 256}, {"ms", "5,3 ms"}}) == "256 muestras (5,3 ms)");
    CHECK(tr("app.io.buffer.a11y", {{"count", 128}}) == "Buffer 128 muestras");
    CHECK(tr("app.io.status.buffer", {{"count", 64}}) == "Buffer: 64 muestras");
    CHECK(tr("app.io.loopback.result", {{"latency", "5,3 ms"}, {"count", 254}}) == "5,3 ms (254 muestras)");
    CHECK(tr("app.cuts.row.reports", {{"kind", "Driver"}, {"count", 3}}) == "Driver \xC2\xB7 3 avisos");
    CHECK(tr("app.cuts.summary.excluded", {{"startup", "0"}, {"count", 2}}) ==
          "No cuentan: 0 al arrancar, 2 parones del sistema");
    CHECK(tr("app.cuts.detail.samples", {{"count", 256}, {"ms", "5,3 ms"}}) ==
          "Con un buffer de 256 muestras (5,3 ms).");
    CHECK(tr("app.settings.plugins.collection.manyMissingOne", {{"count", 4}}) ==
          "4 plugins  \xC2\xB7  \xE2\x96\xB2 1 no instalado");
    CHECK(tr("app.settings.plugins.collection.manyMissingMany", {{"count", 4}, {"missing", 2}}) ==
          "4 plugins  \xC2\xB7  \xE2\x96\xB2 2 no instalados");
    // Los textos de HEAD con el marcador antiguo no se pierden: la clave tiene el mismo texto.
    CHECK(tr("app.cuts.advice.bufferSizes",
             {{"from", "128"}, {"count", 256}, {"fromMs", "2,7 ms"}, {"toMs", "5,3 ms"}}) ==
          "Sube el buffer un escal\xC3\xB3n en Canales \xE2\x80\xBA Dispositivo (de 128 a 256 muestras; de 2,7 "
          "ms a 5,3 ms de latencia).");
}

TEST_CASE_METHOD(JuceFixture, "ws308 x5 en: el motivo largo de la tarjeta se recorta en palabra entera y cabe",
                 "[ws308][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(backlinedsp::i18n::setLanguage("en"));
    const std::string reason = "Blocked by the license of the free edition";
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    PluginCardModel m;
    m.name = "Dynamics";
    m.format = "VST3";
    m.state = CardState::Inactive;
    m.reason = reason;
    m.family = PluginFamily::Dynamics;
    m.eye = EyeStatus::Closed;
    card.setModel(m);
    const auto font = FontRegistry::instance().consoleFont(ConsoleRole::Stat, Density::Normal, TextScale::Normal);
    bool ellipsised = false;
    for (int width = 480; width >= 3 * card.metrics().ctl; --width)
    {
        card.setSize(width, card.metrics().cardFull);
        const auto& l = card.layout();
        if (l.meta == reason || l.meta.size() < 3 || l.meta.compare(l.meta.size() - 3, 3, "\xE2\x80\xA6") != 0)
            continue;
        ellipsised = true;
        const auto stem = l.meta.substr(0, l.meta.size() - 3);
        INFO("ancho " << width << " meta '" << l.meta << "'");
        CHECK(reason.compare(0, stem.size(), stem) == 0);
        CHECK((reason.size() == stem.size() || reason[stem.size()] == ' ')); // termina en palabra entera
        CHECK(juce::GlyphArrangement::getStringWidthInt(font, juce::String::fromUTF8(l.meta.c_str())) <=
              l.text.getWidth());
    }
    CHECK(ellipsised);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws308 templates: el nombre sugerido de un canal sin nombre sale del catalogo en es y en en",
                 "[ws308][widgets][template]")
{
    const LanguageGuard guard;
    for (const char* lang : {"es", "en"})
    {
        REQUIRE(backlinedsp::i18n::setLanguage(lang));
        Rig rig(true, true);
        REQUIRE(rig.rack().runAction("tplopen:ch3") == "ok");
        auto* entry = rig.rack().templateEntryPanel();
        REQUIRE(entry != nullptr);
        const auto name = entry->name().toStdString();
        INFO(lang << ": " << name);
        if (std::string(lang) == "es")
            CHECK(name.rfind("Canal 3 \xC2\xB7 ", 0) == 0);
        else
            CHECK(name.rfind("Channel 3 \xC2\xB7 ", 0) == 0); // «Channel {n}» de en.json
        CHECK(name.rfind(backlinedsp::i18n::tr("app.default.channel", {{"n", 3}}), 0) == 0);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// WS-320: las ramas de error del flujo de plantillas con el reloj inyectado (sin esperar los 15 s reales).
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
struct FlowRig
{
    Rig rig;
    std::int64_t clock = 1000;

    FlowRig()
    {
        rig.rack().setFlowClock([this] { return clock; });
        REQUIRE(rig.rack().runAction("tplopen:ch1") == "ok");
        REQUIRE(rig.rack().templateEntryPanel() != nullptr);
        rig.rack().templateEntryPanel()->setName("Voz base");
        REQUIRE(rig.rack().templateEntryPanel()->submit());
    }
    /// Un aviso del motor cualquiera: la vista vuelve a mirar los plazos del flujo.
    void nudge()
    {
        rig.engine->setMute(ch(3), !rig.engine->state().channels.at(2).mute);
    }
    /// Reemplazar la cadena de ch2 con la plantilla; el flujo queda esperando (o falla) según lo que prepare la prueba.
    void replaceCh2()
    {
        REQUIRE(rig.rack().beginApplyTemplate("Voz base", ch(2)));
        REQUIRE(rig.rack().chooseChannelMenuEntry("mode-replace"));
    }
};

std::string flowMessage(const char* lang, const std::function<void(FlowRig&)>& scenario)
{
    REQUIRE(backlinedsp::i18n::setLanguage(lang));
    FlowRig f;
    scenario(f);
    CHECK(f.rig.statusShown()); // un error: sale en la línea de motivo
    CHECK_FALSE(f.rig.rack().templateFlowActive());
    return f.rig.status();
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws320 templates: reemplazar y el motor no quita a tiempo avisa del plazo",
                 "[ws320][widgets][template]")
{
    const LanguageGuard guard;
    const auto scenario = [](FlowRig& f)
    {
        f.rig.engine->setDeferPluginRemoval(true);
        f.replaceCh2();
        REQUIRE(f.rig.rack().templateFlowActive()); // sigue esperando
        f.clock += 14000;
        f.nudge();
        REQUIRE(f.rig.rack().templateFlowActive()); // aún dentro del plazo
        f.clock += 1001;
        f.nudge();
    };
    CHECK(flowMessage("es", scenario) == "El motor no quit\xC3\xB3 los plugins del canal a tiempo");
    CHECK(flowMessage("en", scenario) == "The engine didn't remove the channel's plugins in time");
}

TEST_CASE_METHOD(JuceFixture, "ws320 templates: si el canal desaparece mientras se quitan los plugins lo dice",
                 "[ws320][widgets][template]")
{
    const LanguageGuard guard;
    const auto scenario = [](FlowRig& f)
    {
        f.rig.engine->setDeferPluginRemoval(true);
        f.replaceCh2();
        REQUIRE(f.rig.rack().templateFlowActive());
        REQUIRE(f.rig.engine->removeChannel(ch(2)) == CommandResult::Ok);
    };
    CHECK(flowMessage("es", scenario) == "El canal ya no existe");
    CHECK(flowMessage("en", scenario) == "The channel no longer exists");
}

TEST_CASE_METHOD(JuceFixture, "ws320 templates: aplicar y el motor no contesta avisa del plazo",
                 "[ws320][widgets][template]")
{
    const LanguageGuard guard;
    const auto scenario = [](FlowRig& f)
    {
        f.rig.engine->setDeferChainImport(true);
        REQUIRE(f.rig.rack().beginApplyTemplate("Voz base", ch(4)));
        REQUIRE(f.rig.rack().templateFlowActive());
        f.clock += 15000; // justo en el plazo: todavía no
        f.nudge();
        REQUIRE(f.rig.rack().templateFlowActive());
        f.clock += 1;
        f.nudge();
    };
    CHECK(flowMessage("es", scenario) == "El motor no respondi\xC3\xB3 al aplicar la plantilla");
    CHECK(flowMessage("en", scenario) == "The engine didn't respond when applying the template");
}

TEST_CASE_METHOD(JuceFixture, "ws320 templates: copiar a medias dice cuantos plugins se copiaron y por que",
                 "[ws320][widgets][copy]")
{
    const LanguageGuard guard;
    // Sin motivo (el resultado no tiene texto): «Se copiaron 1 de 2 plugins».
    const auto noReason = [](FlowRig& f)
    {
        f.rig.engine->failCopyPluginAfter(1, CommandResult::NoChange);
        f.rig.rack().beginCopyChain(ch(1), ch(4));
    };
    CHECK(flowMessage("es", noReason) == "Se copiaron 1 de 2 plugins");
    CHECK(flowMessage("en", noReason) == "Copied 1 of 2 plugins");
    // Con motivo del resultado del motor.
    const auto withReason = [](FlowRig& f)
    {
        f.rig.engine->failCopyPluginAfter(0, CommandResult::Invalid);
        f.rig.rack().beginCopyChain(ch(1), ch(4));
    };
    CHECK(flowMessage("es", withReason) == "Se copiaron 0 de 2 plugins: Operaci\xC3\xB3n no v\xC3\xA1lida");
    CHECK(flowMessage("en", withReason) == "Copied 0 of 2 plugins: Invalid operation");
}

TEST_CASE_METHOD(JuceFixture, "ws320 templates: las seis formas de aplicar con error, en es y en en",
                 "[ws320][widgets][template]")
{
    const LanguageGuard guard;
    struct Case
    {
        const char* code;
        const char* error;
        bool replace; ///< Reemplazar: los plugins anteriores ya se quitaron
        const char* es;
        const char* en;
    };
    const Case cases[] = {
        {"", "", false, "No se pudo aplicar la plantilla", "The template couldn't be applied"},
        {"", "", true,
         "No se pudo aplicar la plantilla. Los plugins anteriores del canal ya se hab\xC3\xAD"
         "an quitado",
         "The template couldn't be applied. The channel's previous plugins had already been removed"},
        {"session.io", "E42", false,
         "No se pudo aplicar la plantilla: E42", // «E42»: literal neutro del simulador; el motor real pasa por
                                                 // `errorDisplayText`
         "The template couldn't be applied: E42"},
        {"session.io", "E42", true,
         "No se pudo aplicar la plantilla: E42. Los plugins anteriores del canal ya se hab\xC3\xAD"
         "an quitado",
         "The template couldn't be applied: E42. The channel's previous plugins had already been removed"},
        {"limit.pluginInstances", "x", false,
         "No se pudo aplicar la plantilla: se alcanz\xC3\xB3 el l\xC3\xADmite de plugins de la edici\xC3\xB3n",
         "The template couldn't be applied: the edition's plugin limit was reached"},
        {"limit.pluginInstances", "x", true,
         "No se pudo aplicar la plantilla: se alcanz\xC3\xB3 el l\xC3\xADmite de plugins de la edici\xC3\xB3n. Los "
         "plugins anteriores del canal ya se hab\xC3\xAD"
         "an quitado",
         "The template couldn't be applied: the edition's plugin limit was reached. The channel's previous plugins "
         "had already been removed"},
    };
    for (const auto& c : cases)
        for (const char* lang : {"es", "en"})
        {
            const auto message = flowMessage(lang,
                                             [&](FlowRig& f)
                                             {
                                                 f.rig.engine->failNextImport(c.code, c.error);
                                                 if (c.replace)
                                                     f.replaceCh2();
                                                 else
                                                     REQUIRE(f.rig.rack().beginApplyTemplate("Voz base", ch(4)));
                                             });
            INFO(lang << " code=" << c.code << " replace=" << c.replace);
            CHECK(message == (std::string(lang) == "es" ? c.es : c.en));
        }
}
