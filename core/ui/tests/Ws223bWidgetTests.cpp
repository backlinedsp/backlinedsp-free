// WS-223 (b y c), adaptado en WS-253 (a): la lista de avisos (se abre sólo con el indicador «Avisos»; ya no hay franja
// ni «uno a la vez») y los detalles de la carga (un solo panel, dos usos), el resumen de la carga. Widgets JUCE sin
// ventana sobre MockEngine; sin escritorio real, sin dispositivos, sin entrada simulada y sin lanzar nada. Nombres de
// TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
    JuceFixture()
    {
        FontRegistry::instance().ensureLoaded();
    }
};

constexpr Density kDensities[] = {Density::Normal, Density::Touch};

struct Rig
{
    explicit Rig(Density density = Density::Normal, ThemeMode theme = ThemeMode::Dark, int width = 1366,
                 int height = 768)
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.density = density;
        o.theme = theme;
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(width, height);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->engineClockText = [](std::int64_t) { return std::string("19:53"); };
        shell->nowText = [] { return std::string("2026-11-19 19:53"); };
        shell->onCopyText = [this](const std::string& text) { copied = text; };
        SettingsInfo info;
        info.appVersion = "0.10.0-beta.21";
        info.engineVersion = "0.10.0-beta.21";
        shell->setSettingsInfo(info);
        refresh();
    }
    void refresh()
    {
        now += 100;
        shell->refresh(now);
    }
    void loss(std::uint64_t id, bool gaveUp = false, int relaunches = 1)
    {
        UiLossInfo l;
        l.id = id;
        l.wallTimeMs = 1'700'000'000'000;
        l.cause = "crash";
        l.relaunches = relaunches;
        l.gaveUp = gaveUp;
        engine->setEngineLifecycle({"engine", l});
    }
    void versions(const std::string& engineVersion, const std::string& appVersion)
    {
        SettingsInfo info;
        info.appVersion = appVersion;
        info.engineVersion = engineVersion;
        shell->setSettingsInfo(info);
    }
    /// Un aviso de carga que el motor mandó a la fuente (como lo reenvía `ProtocolRackSource`).
    void loadNotice(std::uint64_t loadId, const std::string& code, const std::string& message, bool error = false)
    {
        CommandOutcome o;
        o.type = "notice";
        o.result = CommandResult::NoChange;
        o.errorCode = code;
        o.message = message;
        o.loadId = loadId;
        o.level = error ? "error" : "warning";
        shell->showOutcome(o);
    }
    /// La lista de avisos (WS-253 a): cada entrada es una fila; los botones de acción salen al abrir la lista.
    alertsprobe::AlertsProbe alerts()
    {
        return alertsprobe::AlertsProbe(*shell);
    }
    /// WS-253 (a), N7 = Q: la lista de avisos es la parte «Avisos» del panel de avisos y cortes (el panel de la
    /// ventana, que sólo guarda ya los detalles de la carga). `panel()` es la lista si está a la vista y, si no, los
    /// detalles.
    NoticePanel& panel()
    {
        return shell->alertListOpen() ? shell->alertsList() : shell->noticePanel();
    }
    /// La tarjeta que se ve (la del panel de avisos y cortes o la de los detalles), en coordenadas de la ventana.
    juce::Rectangle<int> cardInShell()
    {
        if (shell->alertListOpen())
            return shell->getLocalArea(&shell->rack().cutsPanel(), shell->rack().cutsPanel().cardBounds());
        return shell->noticePanel().cardBounds();
    }
    /// Su botón de cerrar.
    IconButton& closeBtn()
    {
        return shell->alertListOpen() ? shell->rack().cutsPanel().closeButton() : shell->noticePanel().closeButton();
    }
    std::string text(const std::string& key)
    {
        return alerts().textOf(key);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
    std::string copied;
    juce::uint32 now = 1000;
};

const std::string kV1 = "La interfaz se cerró de forma inesperada a las 19:53. El audio no se cortó.";
const std::string kV4 = "El motor en marcha es la 0.10.0-beta.20 y esta aplicación la 0.10.0-beta.21.";

/// V1 + V4 + resumen de carga: tres avisos que no se van solos a la vez.
void threeNotices(Rig& rig)
{
    rig.loss(1);
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.loadNotice(5, "session.gainOutOfRange", "Voz: la ganancia estaba fuera de rango.");
    rig.loadNotice(5, "session.danglingReference", "Guitarra: un envío apuntaba a un canal que no existe.");
    rig.refresh();
}

std::string joined(const std::vector<std::string>& lines)
{
    std::string out;
    for (const auto& l : lines)
        out += (out.empty() ? "" : " ") + l;
    return out;
}

} // namespace

// ---- la lista de avisos (WS-253 a: ya no hay «uno a la vez» ni franja)
// -----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws223c widget: three notices coexist in the list, nothing is shown by itself and opening it marks them seen",
    "[ws223][widgets][one]")
{
    Rig rig;
    threeNotices(rig);
    REQUIRE(rig.shell->noticeCenter().size() == 3);
    REQUIRE(rig.alerts().count() == 3); // conviven los tres: ya no se enseña «sólo el más importante»
    CHECK(rig.alerts().has("ui.loss"));
    CHECK(rig.alerts().has("engine.version"));
    CHECK(rig.alerts().has("load.summary"));
    CHECK(rig.text("ui.loss") == kV1);
    CHECK(rig.text("engine.version") == kV4);
    // Nunca se abre sola y el indicador cuenta los tres sin ver (ámbar: ninguno afecta al sonido).
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
    CHECK(rig.alerts().state().count == 3);
    // Abrirla los marca como vistos y el indicador se apaga; cerrarla no descarta nada.
    rig.shell->openAlertList();
    CHECK(rig.shell->alertListOpen());
    CHECK(rig.alerts().state().look == AlertsLook::Off);
    CHECK(rig.panel().rowCount() == 3);
    for (int i = 0; i < 3; ++i)
        CHECK(rig.panel().rowCloseButton(i) == nullptr); // sin «✕» por fila
    rig.shell->closeAlertList();
    CHECK(rig.shell->noticeCenter().size() == 3);
    rig.refresh();
    CHECK(rig.alerts().count() == 3); // ninguno se va ni vuelve duplicado
    CHECK(rig.alerts().state().look == AlertsLook::Off);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws223c widget: V3 replaces V1 in its place, and asking for the restart from the list shows the confirmation "
    "in V4's own row",
    "[ws223][widgets][one]")
{
    Rig rig;
    threeNotices(rig);
    rig.loss(2, true, 3); // se agotó el relanzamiento
    rig.refresh();
    REQUIRE(rig.alerts().count() == 3); // V3 sustituye a V1 (misma clave): no se añade una cuarta
    CHECK(rig.text("ui.loss").find("3 veces seguidas") != std::string::npos);
    REQUIRE(rig.alerts().actionOf("ui.loss") != nullptr);
    CHECK(rig.alerts().actionOf("ui.loss")->text() == "Guardar informe");

    // Pedir el reinicio desde la lista: la confirmación sustituye al texto de V4 mientras dura.
    REQUIRE(rig.panel().isOpen());
    int v4row = -1;
    for (int i = 0; i < rig.panel().rowCount(); ++i)
        if (rig.panel().actionButton(i) != nullptr && rig.panel().actionButton(i)->text() == "Reiniciar el motor")
            v4row = i;
    REQUIRE(v4row >= 0);
    rig.panel().actionButton(v4row)->onClick();
    CHECK(rig.text("engine.version") == "Reiniciar el motor corta el audio unos segundos.");
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Confirmar reinicio");
    CHECK(rig.panel().isOpen()); // la lista sigue y refleja el cambio
    CHECK(rig.panel().rowCount() == 3);
    // Sin confirmar, a los 10 s V4 vuelve a su texto.
    rig.now += 10'500;
    rig.refresh();
    CHECK(rig.text("engine.version") == kV4);
    CHECK(rig.text("ui.loss").find("3 veces seguidas") != std::string::npos);
}

// ---- lista de avisos
// -----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws223c widget: the indicator opens the list with every notice whole and its own button",
                 "[ws223][widgets][list]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        threeNotices(rig);
        INFO(densityName(d));
        rig.shell->rack().topBar().indicator().onClick(); // el toque en el indicador de la barra superior
        auto& p = rig.panel();
        REQUIRE(p.isOpen());
        CHECK(p.kind() == NoticePanel::Kind::List);
        REQUIRE(p.rowCount() == 3);
        // Orden de la lista y texto ENTERO en las líneas que hagan falta (nada de «…»).
        const auto order = rig.shell->noticeCenter().listOrder();
        REQUIRE(order.size() == 3);
        for (int i = 0; i < 3; ++i)
        {
            CHECK(joined(p.rowLines(i)) == order[static_cast<std::size_t>(i)]->text);
            CHECK(joined(p.rowLines(i)).find("\xE2\x80\xA6") == std::string::npos);
            CHECK(p.rowCloseButton(i) == nullptr); // sin «✕» por fila
        }
        CHECK(rig.alerts().actionOf("ui.loss") == nullptr); // V1: sin botón
        REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
        CHECK(rig.alerts().actionOf("engine.version")->text() == "Reiniciar el motor"); // V4
        REQUIRE(rig.alerts().actionOf("load.summary") != nullptr);
        CHECK(rig.alerts().actionOf("load.summary")->text() == "Ver detalles"); // resumen
        // La tarjeta cabe en la ventana y el «Cerrar» de la cabecera es tocable.
        CHECK(rig.shell->getLocalBounds().contains(rig.cardInShell()));
        CHECK(rig.closeBtn().getHeight() >= layoutFor(d, TextScale::Normal).ctl);

        // Cerrar el panel no descarta nada.
        rig.closeBtn().onClick();
        CHECK_FALSE(p.isOpen());
        CHECK(rig.shell->noticeCenter().size() == 3);
        CHECK(rig.alerts().count() == 3);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws223c widget: Escape closes the panel and the keyboard reaches every button",
                 "[ws223][widgets][list]")
{
    Rig rig;
    threeNotices(rig);
    rig.shell->openAlertList();
    auto& p = rig.panel();
    auto& cuts = rig.shell->rack().cutsPanel();
    REQUIRE(p.isOpen());
    CHECK(rig.closeBtn().getWantsKeyboardFocus());
    CHECK(rig.closeBtn().getTitle().isNotEmpty());
    for (int i = 0; i < p.rowCount(); ++i)
        if (auto* a = p.actionButton(i))
        {
            CHECK(a->getWantsKeyboardFocus());
            CHECK(a->getTitle().isNotEmpty());
        }
    // Escape cierra el panel entero sin descartar nada.
    CHECK(cuts.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(p.isOpen());
    CHECK_FALSE(rig.shell->alertListOpen());
    CHECK(rig.shell->noticeCenter().size() == 3);
    CHECK_FALSE(cuts.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // cerrado: no se come la tecla
}

TEST_CASE_METHOD(JuceFixture, "ws223c widget: a long notice is whole in the list and the row grows in lines",
                 "[ws223][widgets][list]")
{
    Rig rig;
    // Un motor de «versión» larguísima: V4 no cabe en tres líneas (la lista lo enseña entero).
    std::string engineVersion;
    while (engineVersion.size() < 600)
        engineVersion += (engineVersion.empty() ? "" : " ") + std::string("beta con un nombre muy largo");
    rig.versions(engineVersion, "0.10.0-beta.21");
    rig.loadNotice(2, "session.gainOutOfRange", "Voz: ganancia");
    rig.refresh();
    REQUIRE(rig.alerts().has("engine.version"));
    const auto full = rig.shell->noticeCenter().find("engine.version")->text;
    rig.shell->openAlertList();
    REQUIRE(rig.panel().isOpen());
    const int row = rig.alerts().indexOf("engine.version");
    REQUIRE(row >= 0);
    CHECK(rig.panel().rowLines(row).size() > 3);                                        // en las líneas que hagan falta
    CHECK(joined(rig.panel().rowLines(row)) == full);                                   // entero
    CHECK(joined(rig.panel().rowLines(row)).find("\xE2\x80\xA6") == std::string::npos); // sin puntos suspensivos
    CHECK(rig.shell->getLocalBounds().contains(rig.cardInShell()));
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223c widget: a long token without spaces is not lost in the list, it is split in lines",
                 "[ws223][widgets][list]")
{
    // O-b5 (QA 2026-11-25): una palabra de 28+ caracteres sin espacios (la versión del motor, una ruta, un
    // identificador) se ve entera en la fila, partida en varias líneas, y nunca con puntos suspensivos.
    for (const auto density : {Density::Normal, Density::Touch})
        for (const int length : {28, 90, 600})
        {
            Rig rig(density);
            std::string token;
            while (static_cast<int>(token.size()) < length)
                token += "beta-con-un-nombre-muy-largo-";
            token.resize(static_cast<std::size_t>(length));
            INFO(length << " caracteres, densidad " << (density == Density::Touch ? "tactil" : "normal"));
            rig.versions(token, "0.10.0-beta.21");
            rig.refresh();
            REQUIRE(rig.alerts().has("engine.version"));
            const auto full = rig.shell->noticeCenter().find("engine.version")->text;
            REQUIRE(full.find(token) != std::string::npos);
            rig.shell->openAlertList();
            REQUIRE(rig.panel().isOpen());
            const int row = rig.alerts().indexOf("engine.version");
            REQUIRE(row >= 0);
            const auto lines = rig.panel().rowLines(row);
            // La palabra partida en dos líneas lleva un espacio de unión: se compara sin espacios (el texto del motor
            // trae pocos y el token ninguno).
            const auto squash = [](std::string text)
            {
                text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
                return text;
            };
            CHECK(squash(joined(lines)) == squash(full)); // entero: no se pierde ni un carácter
            CHECK(joined(lines).find("â¦") == std::string::npos);
            if (length >= 90)
                CHECK(lines.size() > 3); // la palabra sola ya no cabe en una línea: se parte
            CHECK(rig.shell->getLocalBounds().contains(rig.cardInShell()));
        }
}

// ---- el panel suelto: geometría y desplazamiento
// ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws223b widget: the panel never leaves the window and scrolls with 40 and 200 rows",
                 "[ws223][widgets][panel]")
{
    struct Size
    {
        int w, h;
    };
    for (const auto d : kDensities)
        for (const auto size : {Size{1366, 768}, Size{860, 520}})
            for (const int count : {5, 40, 200})
            {
                NoticePanel panel;
                panel.setStyle(ThemeMode::Dark, d, TextScale::Normal);
                panel.setSize(size.w, size.h);
                std::vector<NoticePanelRow> rows;
                for (int i = 0; i < count; ++i)
                    rows.push_back(
                        {"k" + std::to_string(i),
                         i % 3 == 0 ? "FALTA" : (i % 3 == 1 ? "CORREGIDO" : "OTRA VERSIÓN"),
                         "Canal " + std::to_string(i + 1) +
                             " · Voz: la ganancia de entrada estaba en +18,0 dB y ahora es +12,0 dB. Texto largo "
                             "para que ocupe más de una línea en la tarjeta del panel de detalles.",
                         {},
                         false,
                         i % 3 == 2});
                panel.open(NoticePanel::Kind::Details, "Al abrir «Prueba»", rows);
                INFO(densityName(d) << " " << size.w << "x" << size.h << " filas " << count);
                CHECK(panel.getLocalBounds().contains(panel.cardBounds()));
                CHECK(panel.rowCount() == count);
                const auto view = panel.viewport().getBounds();
                CHECK(panel.getLocalBounds().contains(view));
                if (count >= 40)
                {
                    CHECK(panel.contentHeight() > view.getHeight()); // desplazamiento
                    CHECK(panel.viewport().getViewedComponent()->getHeight() == panel.contentHeight());
                    panel.viewport().setViewPosition(0, panel.contentHeight()); // hasta el final
                    CHECK(panel.viewport().getViewPositionY() > 0);
                    CHECK(panel.viewport().getViewPositionY() + view.getHeight() <= panel.contentHeight());
                }
                else if (size.w == 1366)
                    CHECK(panel.contentHeight() <= view.getHeight()); // 5 filas caben sin barra en una ventana normal
                // Los pies («Copiar», «Cerrar») y el «✕» siguen dentro de la tarjeta, tocables.
                const auto m = layoutFor(d, TextScale::Normal);
                REQUIRE(panel.copyButton() != nullptr);
                REQUIRE(panel.doneButton() != nullptr);
                CHECK(panel.cardBounds().contains(panel.copyButton()->getBounds()));
                CHECK(panel.cardBounds().contains(panel.doneButton()->getBounds()));
                CHECK(panel.cardBounds().contains(panel.closeButton().getBounds()));
                CHECK(panel.copyButton()->getHeight() >= m.ctl);
                CHECK(panel.doneButton()->getHeight() >= m.ctl);
                // Etiquetas: una por fila; el texto de cada fila es el del motor, entero.
                CHECK(joined(panel.rowLines(0)).find("Canal 1") == 0);
            }
}

TEST_CASE_METHOD(JuceFixture, "ws223b widget: the details panel has Copy and Close, Escape and the X close it",
                 "[ws223][widgets][panel]")
{
    NoticePanel panel;
    panel.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    panel.setSize(1366, 768);
    int closed = 0;
    int copied = 0;
    panel.onClose = [&] { ++closed; };
    panel.onCopy = [&] { ++copied; };
    panel.open(NoticePanel::Kind::Details, "Al abrir «Prueba»",
               {{{}, "FALTA", "Falta Comp bajo (VST3); se conservan su estado y sus parámetros", {}, false, false}});
    REQUIRE(panel.isOpen());
    panel.copyButton()->onClick();
    CHECK(copied == 1);
    CHECK(panel.isOpen()); // copiar no cierra
    panel.doneButton()->onClick();
    CHECK_FALSE(panel.isOpen());
    CHECK(closed == 1);
    panel.open(NoticePanel::Kind::Details, "x", {});
    panel.closeButton().onClick();
    CHECK(closed == 2);
    panel.open(NoticePanel::Kind::Details, "x", {});
    CHECK(panel.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK(closed == 3);
}

// ---- resumen de la carga y detalles
// ------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws223b widget: the load summary is a list entry and Ver detalles opens the details",
                 "[ws223][widgets][summary]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        INFO(densityName(d));
        CHECK(rig.alerts().count() == 0); // sin avisos de carga: nada
        rig.loadNotice(5, "session.inputGainClamped", "Voz (+18,0 dB → +12,0 dB)");
        rig.loadNotice(5, "session.danglingReference", "Guitarra: un envío apuntaba a un canal que no existe.");
        rig.loadNotice(5, "session.foreignDataKept", "Esta sesión trae cosas de otra versión de BacklineDSP.");
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1);
        CHECK(rig.alerts().has("load.summary"));
        const auto session = rig.shell->loadTracker().report().sessionName;
        CHECK(rig.text("load.summary") ==
              "Al abrir «" + session + "» se corrigieron 2 cosas y trae cosas de otra versión.");
        auto* details = rig.alerts().actionOf("load.summary");
        REQUIRE(details != nullptr);
        CHECK(details->text() == "Ver detalles");
        details->onClick();

        auto& p = rig.panel();
        REQUIRE(p.isOpen());
        CHECK(p.kind() == NoticePanel::Kind::Details);
        CHECK(p.title() == "Al abrir «" + session + "»");
        REQUIRE(p.rowCount() == 3);
        CHECK(joined(p.rowLines(0)) == "Voz (+18,0 dB → +12,0 dB)"); // texto del motor tal cual
        CHECK(joined(p.rowLines(2)) == "Esta sesión trae cosas de otra versión de BacklineDSP.");
        CHECK(rig.shell->getLocalBounds().contains(p.cardBounds()));

        // «Copiar»: todo el listado con el nombre de la sesión y la fecha.
        p.copyButton()->onClick();
        CHECK(rig.copied == "Al abrir «" + session +
                                "» · 2026-11-19 19:53\n"
                                "CORREGIDO: Voz (+18,0 dB → +12,0 dB)\n"
                                "DESCARTADO: Guitarra: un envío apuntaba a un canal que no existe.\n"
                                "OTRA VERSIÓN: Esta sesión trae cosas de otra versión de BacklineDSP.\n");
        // Cerrar los detalles no quita el resumen de la lista.
        p.doneButton()->onClick();
        CHECK(rig.alerts().count() == 1);
        CHECK(rig.shell->noticeCenter().contains("load.summary"));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223b widget: the summary stays, a reconnection does not repeat it, another load replaces it",
                 "[ws223][widgets][summary]")
{
    Rig rig;
    rig.loadNotice(5, "session.gainOutOfRange", "uno");
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    for (int i = 0; i < 20; ++i) // no se va solo
        rig.refresh();
    CHECK(rig.alerts().count() == 1);
    // El motor reenvía los avisos de la carga al reconectar: mismo texto, no cuenta dos veces.
    rig.loadNotice(5, "session.gainOutOfRange", "uno");
    rig.refresh();
    CHECK(rig.shell->loadTracker().report().corrected == 1);
    CHECK(rig.text("load.summary").find("se corrigió 1 cosa") != std::string::npos);
    CHECK(rig.alerts().count() == 1);
    // Abrir y cerrar la lista (sin «✕» por fila) no lo quita ni lo duplica.
    rig.shell->openAlertList();
    rig.shell->closeAlertList();
    rig.refresh();
    rig.loadNotice(5, "session.gainOutOfRange", "uno");
    rig.refresh();
    CHECK(rig.alerts().count() == 1);
    // Otra carga (otro loadId) lo sustituye por su propio resumen (y vacía lo que era de la sesión anterior).
    rig.loadNotice(6, "session.invalidSendTarget", "dos");
    rig.loadNotice(6, "session.invalidSendTarget", "tres");
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    CHECK(rig.text("load.summary").find("se corrigieron 2 cosas") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223b widget: load notices are not loose reasons and the engine's own notice goes to the list",
                 "[ws223][widgets][summary]")
{
    Rig rig;
    rig.loadNotice(5, "session.foreignDataKept", "Esta sesión trae cosas de otra versión.");
    CHECK_FALSE(rig.shell->noticeVisible()); // antes salía como aviso suelto; ahora es una línea del resumen
    // Un aviso del motor que el usuario no provocó (latencia de un plugin) tampoco sale en la línea de motivo: va a la
    // lista (WS-253 a) y enciende el indicador.
    CommandOutcome latency;
    latency.type = "notice";
    latency.result = CommandResult::NoChange;
    latency.errorCode = "plugin.latencyDiffers";
    latency.message = "La latencia de EQ cambió.";
    rig.shell->showOutcome(latency);
    CHECK_FALSE(rig.shell->noticeVisible());
    REQUIRE(rig.alerts().has("engine.notice.plugin.latencyDiffers"));
    CHECK(rig.text("engine.notice.plugin.latencyDiffers") == "La latencia de EQ cambió.");
    CHECK(rig.alerts().state().look == AlertsLook::Amber);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223b widget: a load error is counted apart in the summary and is the first line of the details",
                 "[ws223][widgets][summary]")
{
    Rig rig;
    rig.loadNotice(5, "session.gainOutOfRange", "Voz: ganancia corregida");
    rig.loadNotice(5, "session.unreadable", "Cue 3: no se pudo leer y se ha descartado", true);
    rig.refresh();
    REQUIRE(rig.alerts().count() == 1);
    const auto session = rig.shell->loadTracker().report().sessionName;
    CHECK(rig.text("load.summary") == "Al abrir «" + session + "» se corrigió 1 cosa y hay 1 error.");
    rig.alerts().actionOf("load.summary")->onClick();
    auto& p = rig.panel();
    REQUIRE(p.isOpen());
    REQUIRE(p.rowCount() == 2);
    CHECK(joined(p.rowLines(0)) == "Cue 3: no se pudo leer y se ha descartado"); // el error, primero
    CHECK(joined(p.rowLines(1)) == "Voz: ganancia corregida");
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws223c widget: an error reason never shares a place with the list: it goes to the reason line, the list "
    "keeps its entries",
    "[ws223][widgets][one][stack]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.loss(1);
        rig.refresh();
        REQUIRE(rig.alerts().count() == 1);
        rig.shell->showNotice(
            {NoticeKind::Error, "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo."});
        rig.refresh();
        INFO(densityName(d));
        REQUIRE(rig.shell->noticeVisible()); // el motivo sale en la línea de la franja de modos
        CHECK(rig.shell->noticeText() == "Otra ventana está usando este motor. Ciérrala y vuelve a intentarlo.");
        CHECK(rig.alerts().count() == 1); // la lista sigue como estaba: un motivo no es una entrada
        CHECK_FALSE(rig.shell->alertListOpen());
        // La línea vive en la franja de modos: no solapa con ninguna otra parte de la franja.
        auto& rack = rig.shell->rack();
        const auto slot = rack.modeBar().reasonArea();
        CHECK_FALSE(slot.isEmpty());
        CHECK(rack.modeBar().getLocalBounds().contains(slot));
        for (const auto& part : rack.modeBar().visibleParts())
            if (part != slot)
                CHECK_FALSE(slot.intersects(part));
    }
}

// ---- segunda pasada de la QA (WS-223 b y c): la confirmación del reinicio y V4, PÁNICO con el panel abierto, 1024 x
// 600 y la pila de avisos de paso con el persistente
// --------------------------------------------------------------------

namespace
{
const std::string kConfirmText = "Reiniciar el motor corta el audio unos segundos.";
const std::string kNotBackText = "El motor no ha vuelto a arrancar. Cierra BacklineDSP y ábrelo de nuevo.";

/// Los pasos del reinicio, falsos: sólo se retienen o fallan a voluntad.
struct FakeRestart
{
    std::atomic<bool> release{true};
    std::atomic<int> shutdownReply{static_cast<int>(ShutdownReply::Stopped)};
    std::atomic<bool> launchOk{true};
    RestartSteps steps()
    {
        RestartSteps s;
        s.requestShutdown = [this]
        {
            while (!release)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return static_cast<ShutdownReply>(shutdownReply.load());
        };
        s.lockHeld = [] { return false; };
        s.launch = [this](std::string& error)
        {
            if (!launchOk)
                error = "no hay ejecutable";
            return launchOk.load();
        };
        return s;
    }
};

template <typename Pred> bool pumpUntil(Rig& rig, Pred done, int rounds = 300)
{
    for (int i = 0; i < rounds && !done(); ++i)
    {
        rig.refresh();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    return done();
}

const CenterNotice* v4Entry(Rig& rig)
{
    return rig.shell->noticeCenter().find("engine.version");
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws223c widget: closing the list on the restart confirmation cancels it and V4 stays (there is no X to dismiss it)",
    "[ws223][widgets][one][restart]")
{
    Rig rig;
    rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
    rig.refresh();
    REQUIRE(rig.alerts().has("engine.version"));
    REQUIRE(rig.text("engine.version") == kV4);
    rig.alerts().actionOf("engine.version")->onClick(); // «Reiniciar el motor» -> confirmación (misma clave que V4)
    REQUIRE(rig.text("engine.version") == kConfirmText);

    rig.shell->closeAlertList();      // cerrar la lista = cancelar la confirmación
    REQUIRE(v4Entry(rig) != nullptr); // V4 NO se pierde
    CHECK(rig.text("engine.version") == kV4);
    REQUIRE(rig.alerts().actionOf("engine.version") != nullptr);
    CHECK(rig.alerts().actionOf("engine.version")->text() == "Reiniciar el motor");
    for (int i = 0; i < 10; ++i) // y no se va con los refrescos siguientes
        rig.refresh();
    CHECK(rig.text("engine.version") == kV4);

    // Otra vez se puede pedir y cancelar...
    rig.alerts().actionOf("engine.version")->onClick();
    CHECK(rig.text("engine.version") == kConfirmText);
    rig.shell->closeAlertList();
    CHECK(rig.text("engine.version") == kV4);
    // ...y V4 sólo desaparece cuando las versiones coinciden (no hay «✕»).
    rig.versions("0.10.0-beta.21", "0.10.0-beta.21");
    for (int i = 0; i < 10; ++i)
        rig.refresh();
    CHECK(rig.shell->noticeCenter().size() == 0);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223c widget: the failure entry stays red with no button and V4 does not come back under it; a "
                 "refused shutdown brings V4 back",
                 "[ws223][widgets][one][restart]")
{
    {
        // «No ha vuelto a arrancar» (el lanzamiento falló): no hay audio; se queda en rojo y sin botón.
        Rig rig;
        rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
        FakeRestart fake;
        fake.launchOk = false;
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.refresh();
        rig.alerts().actionOf("engine.version")->onClick();
        rig.alerts().actionOf("engine.version")->onClick();
        REQUIRE(pumpUntil(rig, [&] { return v4Entry(rig) != nullptr && v4Entry(rig)->text == kNotBackText; }));
        CHECK(v4Entry(rig)->action.empty());
        CHECK(rig.alerts().state().look == AlertsLook::Red);
        for (int i = 0; i < 20; ++i) // V4 no vuelve debajo: el estado de fallo es el que manda
            rig.refresh();
        CHECK(v4Entry(rig)->text == kNotBackText);
        CHECK(rig.alerts().count() == 1);
    }
    {
        // «Reiniciando el motor…»: si el motor no se paró (otra ventana), V4 vuelve.
        Rig rig;
        rig.versions("0.10.0-beta.20", "0.10.0-beta.21");
        FakeRestart fake;
        fake.release = false;
        fake.shutdownReply = static_cast<int>(ShutdownReply::Kept);
        rig.shell->makeRestartSteps = [&] { return fake.steps(); };
        rig.refresh();
        rig.alerts().actionOf("engine.version")->onClick();
        rig.alerts().actionOf("engine.version")->onClick();
        REQUIRE(rig.text("engine.version") == "Reiniciando el motor…");
        for (int i = 0; i < 5; ++i)
            rig.refresh();
        CHECK(rig.text("engine.version") == "Reiniciando el motor…"); // mientras reinicia, V4 no aparece debajo
        fake.release = true; // el motor contesta «otra ventana»: no se reinicia nada
        REQUIRE(pumpUntil(rig, [&] { return v4Entry(rig) != nullptr && v4Entry(rig)->text == kV4; }));
        CHECK(v4Entry(rig)->text == kV4);
    }
}

// ---- PÁNICO con el panel abierto y 1024 x 600
// ------------------------------------------------------------------------------------

namespace
{
struct Size
{
    int w, h;
};
constexpr Size kSizes[] = {{1366, 768}, {1024, 600}};

juce::Rectangle<int> panicIn(Rig& rig)
{
    auto& panic = rig.shell->rack().topBar().panicButton();
    return rig.shell->getLocalArea(&panic, panic.getLocalBounds());
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws223c widget: with the list or the details open a tap on PANIC reaches PANIC and the card never "
                 "covers it",
                 "[ws223][widgets][list][panic]")
{
    for (const auto size : kSizes)
        for (const auto d : kDensities)
            for (const bool details : {false, true})
            {
                Rig rig(d, ThemeMode::Dark, size.w, size.h);
                INFO(densityName(d) << " " << size.w << "x" << size.h << (details ? " detalles" : " lista"));
                if (details)
                {
                    for (int i = 0; i < 40; ++i)
                        rig.loadNotice(5, "session.gainOutOfRange",
                                       "Canal " + std::to_string(i) +
                                           ": la ganancia estaba fuera de rango y se ha cargado "
                                           "en el máximo que admite el motor, que es más bajo que el de la sesión.");
                    rig.refresh();
                    REQUIRE(rig.alerts().actionOf("load.summary") != nullptr);
                    rig.alerts().actionOf("load.summary")->onClick();
                    REQUIRE(rig.panel().kind() == NoticePanel::Kind::Details);
                }
                else
                {
                    threeNotices(rig);
                    rig.shell->openAlertList();
                    REQUIRE(rig.panel().kind() == NoticePanel::Kind::List);
                }
                REQUIRE(rig.panel().isOpen());
                rig.shell->setVisible(
                    true); // sin ventana (no está en el escritorio): sólo para que `getComponentAt` mire
                auto& panic = rig.shell->rack().topBar().panicButton();
                const auto panicBox = panicIn(rig);
                REQUIRE_FALSE(panicBox.isEmpty());
                CHECK_FALSE(rig.cardInShell().intersects(panicBox)); // la tarjeta no lo tapa
                CHECK(rig.shell->getLocalBounds().contains(rig.cardInShell()));
                // Un toque en cada punto de PÁNICO llega a PÁNICO, no al velo del panel.
                for (const auto p : {panicBox.getCentre(), panicBox.getTopLeft().translated(2, 2),
                                     panicBox.getBottomRight().translated(-3, -3)})
                {
                    auto* hit = rig.shell->getComponentAt(p);
                    REQUIRE(hit != nullptr);
                    CHECK((hit == &panic || panic.isParentOf(hit)));
                }
                // Y un punto cualquiera fuera de la tarjeta y de PÁNICO sí lo absorbe el velo (no se toca el Rack).
                const int awayY = rig.cardInShell().getBottom() + 1 < rig.shell->getHeight()
                                      ? rig.cardInShell().getBottom() + 1
                                      : rig.shell->getHeight() / 2;
                auto* away = rig.shell->getComponentAt(juce::Point<int>(rig.shell->getWidth() / 2, awayY));
                REQUIRE(away != nullptr);
                // El velo es el del panel de avisos y cortes (lista) o el de los detalles.
                juce::Component& veil = details ? static_cast<juce::Component&>(rig.shell->noticePanel())
                                                : static_cast<juce::Component&>(rig.shell->rack().cutsPanel());
                CHECK((away == &veil || veil.isParentOf(away)));
            }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223c widget: the list and the details fit 1024x600 in Normal and Touch with 3 and 200 rows",
                 "[ws223][widgets][list][panic]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d, ThemeMode::Dark, 1024, 600);
        INFO(densityName(d));
        threeNotices(rig);
        rig.shell->openAlertList();
        REQUIRE(rig.panel().isOpen());
        CHECK(rig.shell->getLocalBounds().contains(rig.cardInShell()));
        CHECK(rig.closeBtn().getHeight() >= layoutFor(d, TextScale::Normal).ctl);
        CHECK(rig.shell->getLocalBounds().contains(rig.closeBtn().getScreenBounds() - rig.shell->getScreenPosition()));
        rig.closeBtn().onClick();
        CHECK_FALSE(rig.panel().isOpen());

        Rig big(d, ThemeMode::Dark, 1024, 600);
        for (int i = 0; i < 200; ++i)
            big.loadNotice(7, "session.danglingReference", "Aviso número " + std::to_string(i) + " del motor.");
        big.refresh();
        REQUIRE(big.alerts().actionOf("load.summary") != nullptr);
        big.alerts().actionOf("load.summary")->onClick();
        REQUIRE(big.panel().isOpen());
        CHECK(big.panel().rowCount() == 200);
        CHECK(big.shell->getLocalBounds().contains(big.panel().cardBounds()));
        CHECK(big.panel().copyButton() != nullptr);
        CHECK(big.panel().doneButton() != nullptr);
    }
}
