// WS-153 (fase c): interfaz de los cortes de audio con widgets JUCE sin ventana (nada en el escritorio): el contador de
// la barra superior (tres aspectos, objetivo táctil), el panel (capa hija del Rack, no una ventana) con su resumen,
// desglose, último corte, consejo e historial, «Poner a cero» (vale con SHOW), «Exportar informe», Esc y tocar fuera,
// PÁNICO siempre pulsable, la ayuda de WS-154 y Canales › Dispositivo. Los toques llaman a los mismos manejadores que
// un toque real; nunca hay entrada simulada del sistema. Nombres de TEST_CASE solo ASCII.

#include "AlertsProbe.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ui::cuts;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

constexpr std::int64_t kNow = 1'800'000'000'000; // reloj de pared inyectado

CutEntry cutEntry(std::uint64_t seq, CutKind kind, std::int64_t agoMs, double valueMs = 23.0)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.source = kind == CutKind::Driver ? "driver" : "callback";
    e.valueMs = kind == CutKind::Driver ? 0.0 : valueMs;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

CutEntry markEntry(std::uint64_t seq, CutEntryType type)
{
    CutEntry e;
    e.seq = seq;
    e.type = type;
    e.wallTime = "2026-11-12T21:04:10.000+01:00";
    e.device = "Focusrite USB ASIO";
    e.backend = "ASIO";
    e.sampleRate = 48000.0;
    e.bufferSize = 128;
    return e;
}

CutsSince sinceAt(SinceReason reason)
{
    CutsSince s;
    s.wallTimeMs = kNow - 600'000;
    s.wallTime = "2026-11-12T21:04:00.000+01:00";
    s.reason = reason;
    return s;
}

/// Tres cortes: una sobrecarga y dos llamadas tardías, el último hace 12 s, y uno de arranque aparte.
CutsSummary threeCuts()
{
    CutsSummary s;
    s.known = true;
    s.overload = 1;
    s.late = 2;
    s.total = 3;
    s.startup = 1;
    s.since = sinceAt(SinceReason::Open);
    s.last = cutEntry(5, CutKind::Late, 12'000);
    s.lastSeq = 5;
    return s;
}

std::vector<CutEntry> threeCutsLog()
{
    return {markEntry(1, CutEntryType::DeviceOpened), cutEntry(2, CutKind::Startup, 560'000, 60.0),
            cutEntry(3, CutKind::Overload, 300'000, 31.0), cutEntry(4, CutKind::Late, 100'000, 40.0),
            cutEntry(5, CutKind::Late, 12'000, 23.0)};
}

CortesContext asioContext()
{
    CortesContext c;
    c.backend = "ASIO";
    c.engine = EngineState::Running;
    c.bufferSize = 128;
    c.bufferSizes = {64, 128, 256, 512};
    c.sampleRate = 48000.0;
    return c;
}

/// El panel suelto (sin RackView) en un contenedor del tamaño de una ventana, con reloj inyectado.
struct PanelRig
{
    explicit PanelRig(Density d = Density::Normal, int w = 1366, int h = 768) : density(d), width(w), height(h)
    {
        root.setSize(w, h);
        root.addChildComponent(panel);
        panel.setBounds(root.getLocalBounds());
        panel.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        panel.setClock([this] { return now; });
        panel.onRequestLog = [this](std::uint64_t since) { requests.push_back(since); };
        panel.onClosed = [this] { ++closed; };
    }
    void open()
    {
        panel.open({width - 300, 4, 120, layoutFor(density, TextScale::Normal).ctl});
    }
    [[nodiscard]] int ctl() const
    {
        return layoutFor(density, TextScale::Normal).ctl;
    }
    Density density;
    int width, height;
    std::int64_t now = kNow;
    std::vector<std::uint64_t> requests;
    int closed = 0;
    juce::Component root;
    CortesPanel panel;
};

CutsLog loadedLog(const std::vector<CutEntry>& entries)
{
    CutsLog log;
    CutsLogReply reply;
    reply.entries = entries;
    reply.lastSeq = entries.empty() ? 0 : entries.back().seq;
    mergeLog(log, reply);
    return log;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, int width = 1366, int height = 768)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->setVisible(true);
        rack->topBar().setClock([] { return kNow; });
        rack->cutsPanel().setClock([this] { return now; });
    }
    /// El estado del motor con cortes (y su historial) como los publicaría `engine.audio.xruns`.
    void publish(const CutsSummary& s, std::vector<CutEntry> log)
    {
        engine->injectCutsLog(std::move(log));
        engine->injectCuts(s);
    }
    /// El dispositivo del motor simulado pasa a ser un ASIO (el consejo cambia con el tipo de dispositivo).
    void useAsio()
    {
        AudioDeviceInfo device;
        device.backend = "ASIO";
        device.name = "Focusrite USB ASIO";
        device.inputNames = {"In 1", "In 2"};
        device.outputNames = {"Out 1", "Out 2"};
        device.sampleRates = {44100.0, 48000.0};
        device.bufferSizes = {64, 128, 256, 512};
        device.defaultSampleRate = 48000.0;
        device.defaultBufferSize = 128;
        REQUIRE(engine->selectAudioDevice(device) == CommandResult::Ok);
        REQUIRE(engine->state().io.backend == "ASIO");
    }
    void tapCounter()
    {
        auto& counter = rack->topBar().cutsCounter();
        REQUIRE(counter.onClick);
        counter.onClick();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    std::int64_t now = kNow;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos)
{
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, t,
                            pos.toFloat(), t, 1, false);
}

bool contains(const juce::String& text, const char* needle)
{
    return text.contains(juce::String::fromUTF8(needle));
}

int occurrences(const std::string& text, const std::string& needle)
{
    int n = 0;
    for (auto at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1))
        ++n;
    return n;
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

// ---- Contador de la barra -------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget bar: the counter shows the three looks and drops the fill at 60 s",
                 "[ws153][widget][bar]")
{
    std::int64_t clock = kNow;
    CutsCounter counter;
    counter.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
    counter.setSize(120, 44);

    CutsSummary zero;
    zero.known = true;
    counter.setSummary(zero, clock);
    CHECK(counter.look() == CounterLook::Zero);
    CHECK(counter.text() == "0 cortes");

    auto some = threeCuts();
    counter.setSummary(some, clock);
    CHECK(counter.look() == CounterLook::Recent); // el último fue hace 12 s
    CHECK(counter.text() == "3 cortes");
    clock = kNow + 47'000; // 59 s
    counter.tick(clock);
    CHECK(counter.look() == CounterLook::Recent);
    clock = kNow + 49'000; // 61 s
    counter.tick(clock);
    CHECK(counter.look() == CounterLook::Old);

    some.total = 1;
    counter.setSummary(some, clock);
    CHECK(counter.text() == "1 corte");
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget bar: the counter is a button of at least 88 px and one control high",
                 "[ws153][widget][bar]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.publish(threeCuts(), threeCutsLog());
        auto& top = rig.rack->topBar();
        REQUIRE(top.cutsVisible());
        const auto area = top.cutsArea();
        const int ctl = layoutFor(d, TextScale::Normal).ctl;
        INFO((d == Density::Touch ? "tactil" : "normal"));
        CHECK(area.getHeight() >= ctl); // 44 en Normal, 56 en Táctil
        CHECK(area.getWidth() >= 88);
        CHECK(top.cutsCounter().isInteractive());
        CHECK(top.cutsCounter().getWantsKeyboardFocus());
        CHECK(top.cutsCounter().isAccessible()); // con rol de botón (el manejador sólo existe con la ventana real)
        CHECK(top.cutsCounter().getTitle() == "3 cortes de audio. Abrir el panel de cortes");
        CHECK(help::idOf(top.cutsCounter()) == "topbar.xruns");
        // No se solapa con nada de la barra.
        CHECK(top.cutsArea().isEmpty() == false);
        for (const auto& other : top.visibleParts())
            if (other != top.statusArea())
                CHECK_FALSE(other.intersects(area));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws153 widget bar: with the audio closed and no cuts the cuts part is not drawn, the indicator stays",
                 "[ws153][widget][bar]")
{
    // Sin dato de audio (cerrado y sin cortes) no hay medida: la parte de cortes no se pinta (N7 = Q, WS-253: el
    // indicador sigue ahí, con «Avisos», porque es la entrada a la lista de avisos). Con cortes antiguos sí.
    RackTopBar bar;
    bar.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    bar.setSize(1366, RackTopBar::preferredHeight(Density::Normal));
    RackState s;
    s.io.engine = EngineState::Closed;
    bar.setState(s);
    CHECK_FALSE(bar.cutsVisible());
    CHECK_FALSE(bar.cutsArea().isEmpty());
    CHECK(bar.cutsArea() == bar.indicator().getBounds());
    CHECK(bar.indicator().label().cuts.empty());
    CHECK(bar.indicator().label().alerts == "Avisos");
    s.io.xruns = 2;
    bar.setState(s);
    CHECK(bar.cutsVisible());
    s.io.xruns = 0;
    s.io.engine = EngineState::Running;
    bar.setState(s);
    CHECK(bar.cutsVisible());
    CHECK(bar.statusText().contains("0 cortes"));
}

// ---- Abrir, cerrar y PÁNICO -----------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: the counter opens and closes it, Esc and a tap outside close it",
                 "[ws153][widget][panel]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.publish(threeCuts(), threeCutsLog());
        auto& panel = rig.rack->cutsPanel();
        CHECK_FALSE(panel.isOpen());
        rig.tapCounter();
        REQUIRE(panel.isOpen());
        CHECK(panel.isVisible());
        CHECK(rig.rack->topBar().cutsCounter().getTitle().contains("Cerrar el panel"));
        // Es una capa del Rack, no una ventana de escritorio.
        CHECK(panel.getParentComponent() == rig.rack.get());
        CHECK_FALSE(panel.isOnDesktop());
        CHECK(panel.getPeer() == nullptr);

        rig.tapCounter(); // el contador alterna
        CHECK_FALSE(panel.isOpen());

        rig.tapCounter();
        REQUIRE(panel.isOpen());
        CHECK(panel.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
        CHECK_FALSE(panel.isOpen());
        CHECK(rig.rack->topBar().cutsCounter().getTitle().contains("Abrir el panel"));

        rig.tapCounter();
        REQUIRE(panel.isOpen());
        const auto card = panel.cardBounds();
        CHECK(card.getHeight() <= rig.rack->getHeight() * 8 / 10);
        CHECK(rig.rack->getLocalBounds().contains(card));
        panel.mouseDown(mouseAt(panel, {card.getX() / 2, rig.rack->getHeight() - 20})); // fuera de la tarjeta
        CHECK_FALSE(panel.isOpen());

        rig.tapCounter();
        REQUIRE(panel.isOpen());
        CHECK(rig.rack->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))); // Esc con el foco en el Rack
        CHECK_FALSE(panel.isOpen());
        rig.tapCounter();
        panel.closeButton().onClick();
        CHECK_FALSE(panel.isOpen());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: PANIC, the counter and the help button stay pressable under it",
                 "[ws153][widget][panel][panic]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.publish(threeCuts(), threeCutsLog());
        auto& panel = rig.rack->cutsPanel();
        rig.tapCounter();
        REQUIRE(panel.isOpen());
        auto& top = rig.rack->topBar();
        const auto panic = top.panicArea().getCentre();
        const auto counter = top.cutsArea().getCentre();
        const auto help =
            rig.rack->getLocalArea(&rig.rack->modeBar(), rig.rack->modeBar().helpButton().getBounds()).getCentre();
        CHECK_FALSE(panel.hitTest(panic.x, panic.y)); // el toque llega a PÁNICO
        CHECK_FALSE(panel.hitTest(counter.x, counter.y));
        CHECK_FALSE(panel.hitTest(help.x, help.y));
        CHECK(panel.hitTest(10, rig.rack->getHeight() - 10));           // lo demás queda bajo la cortina
        CHECK(panel.cardBounds().intersects(top.panicArea()) == false); // la tarjeta no tapa PÁNICO
        // PÁNICO se enciende con el panel abierto y el panel sigue ahí.
        top.panicButton().onActivate();
        CHECK(rig.engine->state().panic.on);
        CHECK(panel.isOpen());
        // Cerrada la capa, el hit vuelve a ser falso en todo el Rack.
        panel.close();
        CHECK_FALSE(panel.hitTest(10, rig.rack->getHeight() - 10));
    }
}

// ---- Contenido del panel --------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: summary, breakdown, last cut, not counted and advice",
                 "[ws153][widget][panel]")
{
    PanelRig rig;
    rig.panel.setState(threeCuts(), asioContext());
    rig.panel.setLog(loadedLog(threeCutsLog()));
    rig.open();
    const auto text = rig.panel.bodyText();
    CHECK(contains(text, "cortes de audio"));
    CHECK(contains(text, "desde que se abrió el audio, a las 21:04"));
    CHECK(contains(text, "Se guardan en el historial."));
    CHECK(contains(text, "El equipo tardó en procesar"));
    CHECK(contains(text, "Windows llamó tarde al audio"));
    CHECK(contains(text, "La tarjeta o su driver avisó de un corte"));
    CHECK(contains(text, "Suele ser la CPU al límite o un plugin pesado."));
    CHECK(contains(text, "la más frecuente")); // las llamadas tardías (2 de 3)
    CHECK(occurrences(text.toStdString(), "la más frecuente") == 1);
    CHECK(contains(text, "Último: hace 12 s · Windows llamó tarde · 23 ms"));
    CHECK(contains(text, "Con un búfer de 256 muestras (5,3 ms); llevaba 3 min 40 s con el audio en marcha."));
    CHECK(contains(text, "No cuentan en el total"));
    CHECK(contains(text, "Al arrancar el audio"));
    CHECK(contains(text, "Parones del sistema"));
    CHECK(contains(text, "Qué probar primero"));
    CHECK(contains(text, "Sube el búfer un escalón en Canales › Dispositivo (de 128 a 256 muestras"));
    CHECK(contains(text, "Después:"));
    CHECK(contains(text, "Historial"));
    CHECK(contains(text, "Los últimos 200 sucesos; se guardan aunque pongas a cero."));
    // La palabra «xrun» sólo sale en el título del panel; el cuerpo no la usa.
    CHECK_FALSE(text.containsIgnoreCase("xrun"));
    CHECK(rig.panel.resetButton().isVisible());
    CHECK(rig.panel.resetButton().isEnabled());
    CHECK(rig.panel.resetButton().text() == "Poner a cero");
    CHECK(rig.panel.exportButton().text() == "Exportar informe");
    CHECK(rig.panel.exportButton().isVisible());
    CHECK(rig.panel.deviceButton().isVisible()); // el consejo remite a Dispositivo
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: the empty state, with nothing to touch", "[ws153][widget][panel]")
{
    PanelRig rig;
    CutsSummary s;
    s.known = true;
    s.since = sinceAt(SinceReason::Open);
    rig.panel.setState(s, asioContext());
    rig.panel.setLog(loadedLog({markEntry(1, CutEntryType::DeviceOpened)}));
    rig.open();
    const auto text = rig.panel.bodyText();
    CHECK(contains(text, "Sin cortes de audio desde las 21:04. Todo bien."));
    CHECK(contains(text, "Todavía no ha habido ningún corte"));
    CHECK(contains(text, "No hace falta tocar nada."));
    CHECK(contains(text, "Nada aparte: 0 al arrancar · 0 parones"));
    CHECK(contains(text, "El equipo tardó en procesar")); // las tres filas aunque valgan 0
    CHECK(contains(text, "La tarjeta o su driver avisó de un corte"));
    CHECK_FALSE(contains(text, "la más frecuente")); // con total 0 ninguna se marca
    CHECK_FALSE(rig.panel.deviceButton().isVisible());
    CHECK(rig.panel.resetButton().isEnabled()); // a cero desde la apertura: se puede reiniciar

    // Ya puesto a cero por el usuario y sin cortes nuevos: nada que reiniciar, atenuado.
    s.since = sinceAt(SinceReason::User);
    rig.panel.setState(s, asioContext());
    CHECK_FALSE(rig.panel.resetButton().isEnabled());
    CHECK(contains(rig.panel.bodyText(), "Sin cortes de audio desde las 21:04. Todo bien."));
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: an engine without xruns shows only the total and says so",
                 "[ws153][widget][panel]")
{
    PanelRig rig;
    CutsSummary legacy;
    legacy.known = false;
    legacy.total = 4;
    rig.panel.setState(legacy, asioContext());
    rig.open();
    const auto text = rig.panel.bodyText();
    CHECK(contains(
        text,
        "Este motor no distingue la causa de los cortes. Actualiza BacklineDSP para ver el desglose y el historial."));
    CHECK_FALSE(contains(text, "El equipo tardó en procesar"));
    CHECK_FALSE(contains(text, "Qué probar primero"));
    CHECK_FALSE(contains(text, "Historial"));
    CHECK(rig.panel.resetButton().isVisible());
    CHECK(rig.panel.resetButton().isEnabled());
    CHECK(rig.panel.exportButton().isVisible()); // el informe sigue disponible
    CHECK_FALSE(rig.panel.deviceButton().isVisible());
    CHECK(rig.requests.empty()); // un motor anterior no tiene audio.xrunLog: no se pide
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: with the audio stopped it says so and offers Dispositivo",
                 "[ws153][widget][panel]")
{
    PanelRig rig;
    CutsSummary s;
    s.known = true;
    auto ctx = asioContext();
    ctx.engine = EngineState::Closed;
    rig.panel.setState(s, ctx);
    rig.open();
    CHECK(contains(rig.panel.bodyText(), "El audio no está en marcha. Abre un dispositivo en Canales › Dispositivo."));
    CHECK(rig.panel.deviceButton().isVisible());
    CHECK_FALSE(rig.panel.resetButton().isVisible());
    CHECK_FALSE(contains(rig.panel.bodyText(), "Qué probar primero"));
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: the advice follows the cause and the device kind",
                 "[ws153][widget][panel]")
{
    PanelRig rig;
    CutsSummary s;
    s.known = true;
    s.driver = 5;
    s.total = 5;
    auto ctx = asioContext();
    ctx.backend = "Windows Audio";
    rig.panel.setState(s, ctx);
    rig.panel.setLog(loadedLog({markEntry(1, CutEntryType::DeviceOpened)}));
    rig.open();
    auto text = rig.panel.bodyText();
    CHECK(contains(text, "Revisa el cable y el puerto USB (prueba otro puerto directo, sin concentrador)."));
    CHECK_FALSE(text.containsIgnoreCase("sube el búfer"));
    CHECK_FALSE(rig.panel.deviceButton().isVisible());

    ctx.backend = "ASIO";
    rig.panel.setState(s, ctx);
    text = rig.panel.bodyText();
    CHECK(contains(text, "Sube el búfer en el panel de control del driver ASIO de la tarjeta"));

    // Pocos cortes: observar, sin consejos concretos.
    s.driver = 2;
    s.total = 2;
    rig.panel.setState(s, ctx);
    text = rig.panel.bodyText();
    CHECK(contains(text, "Con tan pocos cortes puede ser casual."));
    CHECK_FALSE(contains(text, "Después:"));

    // Con SHOW activo, el paso que cambia el dispositivo lo avisa.
    s.overload = 6;
    s.total = 8;
    ctx.showMode = true;
    rig.panel.setState(s, ctx);
    CHECK(contains(rig.panel.bodyText(), "Con SHOW activo no puedes cambiarlo; hazlo en el descanso."));
}

// ---- Historial ------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget history: it is asked for on opening and incrementally when lastSeq changes",
                 "[ws153][widget][history]")
{
    PanelRig rig;
    auto s = threeCuts();
    // Cerrado no consulta nada.
    rig.panel.setState(s, asioContext());
    CHECK(rig.requests.empty());
    rig.open();
    REQUIRE(rig.requests.size() == 1);
    CHECK(rig.requests[0] == 0); // al abrir: todo lo que queda

    CutsLog log = loadedLog(threeCutsLog());
    rig.panel.setLog(log);
    CHECK(rig.panel.historyRows().size() == 5);

    // Mismo `lastSeq`: no se vuelve a pedir, ni con el temporizador.
    rig.panel.setState(s, asioContext());
    rig.panel.tickOnce();
    CHECK(rig.requests.size() == 1);

    // Cambia `lastSeq`: se pide solo lo nuevo (desde el último visto).
    s.lastSeq = 7;
    s.total = 5;
    s.late = 4;
    rig.panel.setState(s, asioContext());
    REQUIRE(rig.requests.size() == 2);
    CHECK(rig.requests[1] == 5);
    CutsLogReply more;
    more.entries = {cutEntry(5, CutKind::Late, 12'000), cutEntry(6, CutKind::Overload, 5'000, 33.0),
                    cutEntry(7, CutKind::Late, 1'000, 28.0)};
    more.lastSeq = 7;
    mergeLog(log, more);
    rig.panel.setLog(log);
    CHECK(rig.panel.historyRows().size() == 7); // sin duplicar el 5
    // El mismo `lastSeq` ya servido no se pide otra vez.
    rig.panel.setState(s, asioContext());
    CHECK(rig.requests.size() == 2);
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget history: filters, newest first, marks and the detail on tap",
                 "[ws153][widget][history]")
{
    PanelRig rig;
    auto entries = threeCutsLog();
    entries.push_back(markEntry(6, CutEntryType::Reset));
    entries.push_back(cutEntry(7, CutKind::Overload, 2'000, 31.0));
    auto s = threeCuts();
    s.lastSeq = 7;
    rig.panel.setState(s, asioContext());
    rig.panel.setLog(loadedLog(entries));
    rig.open();
    // Por defecto: desde el último cero (la marca y lo posterior).
    CHECK(rig.panel.filter() == HistoryFilter::SinceReset);
    REQUIRE(rig.panel.historyRows().size() == 2);
    CHECK(rig.panel.historyRows()[0].seq == 7);
    CHECK(rig.panel.historyRows()[0].text == "El equipo tardó en procesar · 31 ms");
    CHECK(rig.panel.historyRows()[1].text == "Contador puesto a cero");
    CHECK(rig.panel.filterButton(HistoryFilter::SinceReset).isToggled());

    rig.panel.filterButton(HistoryFilter::All).onClick();
    CHECK(rig.panel.filter() == HistoryFilter::All);
    CHECK(rig.panel.historyRows().size() == 7);
    CHECK(rig.panel.historyRows().back().text.find("Se abrió «Focusrite USB ASIO»") == 0);
    rig.panel.filterButton(HistoryFilter::CutsOnly).onClick();
    CHECK(rig.panel.historyRows().size() == 5);
    CHECK(rig.panel.filterButton(HistoryFilter::CutsOnly).isToggled());
    CHECK_FALSE(rig.panel.filterButton(HistoryFilter::All).isToggled());

    // Tocar una fila enseña su detalle; volver a tocarla lo esconde.
    const auto before = rig.panel.bodyHeight();
    rig.panel.selectHistoryRow(7);
    CHECK(rig.panel.selectedHistorySeq() == 7);
    CHECK(rig.panel.bodyHeight() > before);
    rig.panel.selectHistoryRow(7);
    CHECK(rig.panel.selectedHistorySeq() == 0);
    CHECK(rig.panel.bodyHeight() == before);
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget history: dropped events, loading and a failure that retries by itself",
                 "[ws153][widget][history]")
{
    PanelRig rig;
    rig.panel.setState(threeCuts(), asioContext());
    rig.open();
    // Aún sin respuesta: «Cargando…».
    CHECK(contains(rig.panel.bodyText(), "Cargando…"));

    CutsLog log;
    failLog(log, "");
    rig.panel.setLog(log);
    CHECK(contains(rig.panel.bodyText(), "No se pudo leer el historial. Se reintenta solo."));
    CHECK(contains(rig.panel.bodyText(), "Sin cortes") == false); // el resumen sigue visible
    CHECK(contains(rig.panel.bodyText(), "El equipo tardó en procesar"));
    const auto requestsBefore = rig.requests.size();
    rig.now += 1'000;
    rig.panel.tickOnce();
    CHECK(rig.requests.size() == requestsBefore); // aún no toca
    rig.now += 3'000;
    rig.panel.tickOnce();
    CHECK(rig.requests.size() == requestsBefore + 1); // al cabo de 3 s reintenta

    CutsLogReply reply;
    reply.entries = threeCutsLog();
    reply.lastSeq = 5;
    reply.dropped = 4;
    reply.droppedEvents = 2;
    mergeLog(log, reply);
    rig.panel.setLog(log);
    const auto text = rig.panel.bodyText();
    CHECK_FALSE(contains(text, "No se pudo leer el historial"));
    CHECK(contains(text, "Hay 4 sucesos anteriores que ya no se guardan."));
    CHECK(contains(text, "2 cortes no llegaron al historial."));
}

// ---- Órdenes --------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: Poner a cero works, with SHOW too, and keeps the history",
                 "[ws153][widget][reset]")
{
    for (const bool show : {false, true})
    {
        Rig rig;
        rig.engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
        rig.publish(threeCuts(), threeCutsLog());
        if (show)
            REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
        rig.tapCounter();
        auto& panel = rig.rack->cutsPanel();
        REQUIRE(panel.isOpen());
        REQUIRE(panel.resetButton().isEnabled());
        const auto notices = alertsprobe::rackNotices(*rig.rack).confirmed();
        panel.resetButton().onClick(); // el manejador del toque

        CHECK(rig.engine->state().io.xruns == 0);
        CHECK(rig.engine->state().io.cuts.since->reason == SinceReason::User);
        CHECK(rig.engine->state().io.cuts.total == 0);
        // El panel sigue abierto, con 0, el nuevo «desde» y el historial intacto más la marca de reinicio.
        CHECK(panel.isOpen());
        CHECK(contains(panel.bodyText(), "Sin cortes de audio desde las 21:30. Todo bien."));
        CHECK_FALSE(panel.resetButton().isEnabled());
        panel.filterButton(HistoryFilter::All).onClick();
        const auto& rows = panel.historyRows();
        REQUIRE(rows.size() == 6);
        CHECK(rows.front().text == "Contador puesto a cero");
        CHECK(rows.back().text.find("Se abrió") == 0); // lo anterior se conserva
        // WS-253 (a): «Contador a cero · HH:MM» es una confirmación de lo que se acaba de hacer: ya no se muestra.
        CHECK(alertsprobe::rackNotices(*rig.rack).confirmed() > notices);
        CHECK_FALSE(rig.rack->reasonLine().active());
        CHECK(rig.rack->topBar().cutsCounter().text() == "0 cortes");
        CHECK(rig.rack->topBar().cutsCounter().look() == CounterLook::Zero);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: Exportar informe uses the diagnostics order of the device screen",
                 "[ws153][widget][export]")
{
    Rig rig;
    rig.publish(threeCuts(), threeCutsLog());
    rig.tapCounter();
    const auto before = rig.engine->diagnostics().seq;
    rig.rack->cutsPanel().exportButton().onClick();
    CHECK(rig.engine->diagnostics().seq == before + 1);
    CHECK(rig.engine->diagnostics().kind == DiagnosticsState::Kind::Save);
    CHECK(rig.engine->diagnostics().ok);
    // Y el resumen para copiar sale por su propio manejador (sin tocar el portapapeles del equipo en la prueba).
    std::string copied;
    rig.rack->cutsPanel().onCopy = [&](const std::string& t) { copied = t; };
    rig.rack->cutsPanel().copyButton().onClick();
    CHECK(copied.find("Cortes de audio: 3") != std::string::npos);
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: Ir a Dispositivo closes it and opens Channels, Device",
                 "[ws153][widget][panel]")
{
    Rig rig;
    rig.useAsio();
    auto s = threeCuts();
    rig.publish(s, threeCutsLog());
    rig.tapCounter();
    auto& panel = rig.rack->cutsPanel();
    REQUIRE(panel.deviceButton().isVisible()); // el consejo con ASIO o exclusivo remite a Dispositivo
    panel.deviceButton().onClick();
    CHECK_FALSE(panel.isOpen());
    CHECK(rig.rack->currentView() == RackView::MainView::Io);
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: the whole log flow runs against the source (open, new cut, reset)",
                 "[ws153][widget][history]")
{
    Rig rig;
    rig.engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
    auto s = threeCuts();
    rig.publish(s, threeCutsLog());
    CHECK(rig.engine->xrunLogRequests() == 0); // cerrado, nada
    rig.tapCounter();
    CHECK(rig.engine->xrunLogRequests() == 1);
    CHECK(rig.engine->lastXrunLogSince() == 0);
    auto& panel = rig.rack->cutsPanel();
    CHECK(panel.filter() == HistoryFilter::SinceReset);
    CHECK(panel.historyRows().size() == 5);

    // Un corte nuevo mientras está abierto: se pide solo lo posterior a lo visto.
    auto entries = threeCutsLog();
    entries.push_back(cutEntry(6, CutKind::Overload, 500, 35.0));
    s.overload = 2;
    s.total = 4;
    s.lastSeq = 6;
    s.last = entries.back();
    rig.publish(s, entries);
    CHECK(rig.engine->xrunLogRequests() == 2);
    CHECK(rig.engine->lastXrunLogSince() == 5);
    CHECK(panel.historyRows().size() == 6);
    CHECK(panel.historyRows().front().seq == 6);
    CHECK(rig.rack->topBar().cutsCounter().look() == CounterLook::Recent);

    // Con el panel cerrado no se pide nada más.
    panel.close();
    entries.push_back(cutEntry(7, CutKind::Late, 100, 30.0));
    s.lastSeq = 7;
    rig.publish(s, entries);
    CHECK(rig.engine->xrunLogRequests() == 2);

    // Un historial que falla: error visible, y se rehace solo.
    rig.engine->failNextXrunLog();
    rig.tapCounter();
    CHECK(contains(panel.bodyText(), "No se pudo leer el historial. Se reintenta solo."));
    rig.now += 3'500;
    panel.tickOnce();
    CHECK_FALSE(contains(panel.bodyText(), "No se pudo leer el historial"));
    CHECK(panel.historyRows().size() == 7);
}

// ---- Tamaños y ayuda ------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: every control is at least one control high in Normal and Tactil",
                 "[ws153][widget][touch]")
{
    for (const auto d : kDensities)
    {
        PanelRig rig(d);
        auto entries = threeCutsLog();
        entries.push_back(markEntry(6, CutEntryType::Reset));
        entries.push_back(cutEntry(7, CutKind::Overload, 2'000, 31.0));
        auto s = threeCuts();
        s.lastSeq = 7;
        rig.panel.setState(s, asioContext());
        rig.panel.setLog(loadedLog(entries));
        rig.open();
        rig.panel.setFilter(HistoryFilter::All);
        const int ctl = rig.ctl();
        INFO((d == Density::Touch ? "tactil" : "normal"));
        for (auto* b :
             {&rig.panel.resetButton(), &rig.panel.exportButton(), &rig.panel.copyButton(), &rig.panel.closeButton(),
              &rig.panel.deviceButton(), &rig.panel.filterButton(HistoryFilter::SinceReset),
              &rig.panel.filterButton(HistoryFilter::CutsOnly), &rig.panel.filterButton(HistoryFilter::All)})
        {
            REQUIRE(b->isVisible());
            CHECK(b->getHeight() >= ctl);
            CHECK(b->getWidth() >= ctl);
            CHECK(b->contentFits());
        }
        CHECK(ctl == (d == Density::Touch ? 56 : 44));
        const auto rows = rig.panel.historyRowBounds();
        REQUIRE(rows.size() == 7);
        for (const auto& r : rows)
            CHECK(r.getHeight() >= ctl);
        // Los objetivos no se pegan: al menos el hueco de la densidad entre botones contiguos.
        const auto gap = layoutFor(d, TextScale::Normal).gap;
        const auto reset = rig.panel.resetButton().getBounds();
        const auto exportB = rig.panel.exportButton().getBounds();
        CHECK_FALSE(reset.expanded(gap - 1).intersects(exportB));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws153 widget help: every control of the open panel has help and the texts keep xrun to one mention",
                 "[ws153][widget][help]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        auto entries = threeCutsLog();
        entries.push_back(markEntry(6, CutEntryType::Reset));
        auto s = threeCuts();
        s.lastSeq = 6;
        rig.publish(s, entries);
        rig.tapCounter();
        REQUIRE(rig.rack->cutsPanel().isOpen());
        int controls = 0;
        std::vector<std::string> missing;
        std::function<void(juce::Component&)> walk = [&](juce::Component& c)
        {
            for (auto* child : c.getChildren())
            {
                if (!child->isVisible())
                    continue;
                if (dynamic_cast<HelpLayer*>(child) == nullptr && dynamic_cast<HelpZone*>(child) == nullptr)
                    if (auto* dc = dynamic_cast<DesignComponent*>(child); dc != nullptr && dc->isInteractive())
                    {
                        ++controls;
                        const auto* owner = help::ownerOf(child);
                        if (owner == nullptr || help::find(help::idOf(*owner).toStdString()) == nullptr)
                            missing.push_back(child->getTitle().toStdString());
                    }
                walk(*child);
            }
        };
        walk(rig.rack->cutsPanel());
        INFO((d == Density::Touch ? "tactil" : "normal"));
        CHECK(controls >= 8); // cerrar, poner a cero, 3 filtros, historial, exportar, copiar (y Dispositivo)
        CHECK(missing.empty());
        // Cada zona de texto del panel también lleva su ayuda.
        for (const auto* id :
             {"cortes.panel", "cortes.cerrar", "cortes.reset", "cortes.desde", "cortes.causa.overload",
              "cortes.causa.late", "cortes.causa.driver", "cortes.startup", "cortes.interrupciones", "cortes.ultimo",
              "cortes.consejo", "cortes.historial", "cortes.filtro", "cortes.exportar", "cortes.copiar",
              "cortes.irdispositivo", "topbar.xruns", "io.xruns", "io.reset"})
        {
            INFO(id);
            const auto* entry = help::find(id);
            REQUIRE(entry != nullptr);
            const std::string text(entry->text);
            CHECK(occurrences(text, "xrun") <= 1);
        }
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws153 widget help: in help mode a touch on the counter shows its help and does not open the panel",
                 "[ws153][widget][help]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.publish(threeCuts(), threeCutsLog());
        rig.rack->setHelpMode(true);
        auto& layer = rig.rack->helpLayer();
        REQUIRE(layer.mode());
        const auto at = rig.rack->topBar().cutsArea().getCentre();
        layer.mouseDown(mouseAt(layer, rig.rack->getLocalPoint(&rig.rack->topBar(), at)));
        REQUIRE(layer.bubbleVisible());
        CHECK(layer.bubbleOwner() == &rig.rack->topBar().cutsCounter());
        CHECK(layer.bubbleText().contains("Cortes de audio (xruns)"));
        CHECK(layer.bubbleText().contains("la causa de cada corte"));
        CHECK_FALSE(rig.rack->cutsPanel().isOpen()); // la capa se traga el toque: no abre el panel
        rig.rack->setHelpMode(false);
    }
}

// ---- Canales > Dispositivo ------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws153 widget device: the reset button is coherent with the panel and the number is the same",
                 "[ws153][widget][io]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    engine->setCutsNow(kNow, "2026-11-12T21:30:00.000+01:00");
    IoView view(*engine, nullptr);
    view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    view.setSize(1280, 720);
    juce::String status;
    view.onResult = [&](CommandResult, const juce::String& text) { status = text; };
    view.refresh();

    CHECK(view.resetButton().text() == "Poner a cero");
    CHECK(view.resetButton().getTitle() == "Poner a cero el contador de cortes de audio");
    CHECK(help::idOf(view.resetButton()) == "io.reset");
    // A cero desde la apertura: se puede reiniciar (como en el panel).
    auto s = threeCuts();
    s.total = 0;
    s.overload = s.late = 0;
    s.startup = 0;
    engine->injectCuts(s);
    view.refresh();
    CHECK(view.resetButton().getAlpha() == 1.0f);

    s = threeCuts();
    engine->injectCuts(s);
    view.refresh();
    CHECK(engine->state().io.xruns == 3); // el mismo número que enseña la barra
    CHECK(view.resetButton().getAlpha() == 1.0f);
    view.resetXruns();
    CHECK(engine->state().io.xruns == 0);
    CHECK(status.startsWith("Contador a cero"));
    view.refresh();
    CHECK(view.resetButton().getAlpha() < 1.0f); // ya puesto a cero por el usuario: atenuado, igual que en el panel
    CHECK(engine->state().io.cuts.since->reason == SinceReason::User);
}

// ---- Correcciones de la QA: despacho real de la barra con el panel abierto, consejo con el búfer del motor, anchos
// ----

namespace
{
/// El componente que recibiría el toque en `target` (despacho de JUCE: `getComponentAt`), y el toque entregado a sus
/// manejadores (`mouseDown` y `mouseUp`), como un dedo real; sin entrada del sistema.
juce::Component* hitAt(RackView& rack, juce::Component& target)
{
    const auto point = rack.getLocalArea(target.getParentComponent(), target.getBounds()).getCentre();
    auto* hit = rack.getComponentAt(point);
    REQUIRE(hit != nullptr);
    INFO(target.getTitle().toStdString());
    CHECK((hit == &target || target.isParentOf(hit)));
    return hit;
}

void tap(juce::Component& hit)
{
    const auto centre = hit.getLocalBounds().getCentre();
    hit.mouseDown(mouseAt(hit, centre));
    hit.mouseUp(mouseAt(hit, centre));
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws153 widget panel: PANIC, SHOW and the cue buttons answer the first touch with the panel open (real dispatch)",
    "[ws153][widget][panel][panic]")
{
    for (const auto d : kDensities)
    {
        Rig rig(d);
        rig.publish(threeCuts(), threeCutsLog());
        auto& top = rig.rack->topBar();
        auto& panel = rig.rack->cutsPanel();
        rig.tapCounter();
        REQUIRE(panel.isOpen());
        INFO((d == Density::Touch ? "tactil" : "normal"));

        // Cue siguiente y anterior: un solo toque cada uno.
        const auto cueBefore = rig.engine->state().activeSnapshotIndex;
        tap(*hitAt(*rig.rack, top.nextButton()));
        CHECK(rig.engine->state().activeSnapshotIndex == cueBefore + 1);
        tap(*hitAt(*rig.rack, top.prevButton()));
        CHECK(rig.engine->state().activeSnapshotIndex == cueBefore);
        CHECK(panel.isOpen());

        // SHOW: el primer toque lo activa.
        CHECK_FALSE(rig.engine->state().showMode);
        tap(*hitAt(*rig.rack, top.showSwitch()));
        CHECK(rig.engine->state().showMode);
        CHECK(panel.isOpen());

        // PÁNICO: el primer toque lo enciende.
        CHECK_FALSE(rig.engine->state().panic.on);
        tap(*hitAt(*rig.rack, top.panicButton()));
        CHECK(rig.engine->state().panic.on);
        CHECK(panel.isOpen());

        // El resto de la barra (por ejemplo un hueco sin control) y la ventana siguen bajo la cortina.
        auto* under = rig.rack->getComponentAt(juce::Point<int>(10, rig.rack->getHeight() - 10));
        CHECK(under == &panel);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: the advice uses the buffer and rate of the engine, not the session",
                 "[ws153][widget][advice]")
{
    Rig rig;
    rig.useAsio();
    rig.engine->injectEngineAudio(44100.0, 256); // el motor tiene abierto 256 a 44,1 kHz
    rig.publish(threeCuts(), threeCutsLog());
    rig.tapCounter();
    const auto text = rig.rack->cutsPanel().bodyText();
    CHECK(contains(text, "de 256 a 512 muestras; de 5,8 ms a 11,6 ms de latencia"));
    CHECK(contains(text, "Con un búfer de 235 muestras (5,3 ms)")); // el periodo del corte con la tasa del motor
    CHECK_FALSE(contains(text, "de 128 a 256 muestras"));
    CHECK_FALSE(contains(text, "de 64 a 128 muestras"));
}

TEST_CASE_METHOD(JuceFixture, "ws153 widget bar: with cuts the counter outlives the status text at narrow widths",
                 "[ws153][widget][bar]")
{
    for (const auto d : kDensities)
    {
        int shown = 0;
        for (int width = 560; width <= 1100; width += 20)
        {
            RackTopBar bar;
            bar.setStyle(Theme(ThemeMode::Dark), d);
            bar.setSize(width, RackTopBar::preferredHeight(d));
            bar.setClock([] { return kNow; });
            RackState s;
            s.io.engine = EngineState::Running;
            s.io.xruns = 3;
            s.io.cuts = threeCuts();
            s.sampleRate = 48000.0;
            s.bufferSize = 64;
            bar.setState(s);
            INFO(width);
            if (bar.level() >= TopBarLevel::NoStatus && bar.plan().fits)
            {
                ++shown;
                CHECK_FALSE(bar.cutsArea().isEmpty()); // kHz, búfer y CPU se fueron; el contador sigue
                // Al estrecharse el rótulo se acorta (WS-253, ronda 4): nunca por debajo de un control.
                CHECK(bar.cutsArea().getWidth() >= layoutFor(d, TextScale::Normal).ctl);
                if (bar.plan().indicator == IndicatorLevel::Full)
                    CHECK(bar.cutsArea().getWidth() >= 88);
                CHECK(bar.cutsCounter().isVisible());
                const auto parts = bar.visibleParts();
                for (std::size_t i = 0; i < parts.size(); ++i)
                    for (std::size_t j = i + 1; j < parts.size(); ++j)
                        CHECK_FALSE(parts[i].intersects(parts[j]));
            }
        }
        CHECK(shown > 0);
    }
}

// ---- B1b: el panel se cierra siempre que se abre otra capa o cambia el modo; nunca queda un velo que consuma un toque
// ----

namespace
{
void requirePanelGone(Rig& rig)
{
    auto& panel = rig.rack->cutsPanel();
    CHECK_FALSE(panel.isOpen());
    CHECK_FALSE(panel.isVisible());
    // Ningún toque cae ya en el panel: ni en su zona ni en el hueco que antes cubría la cortina.
    for (const auto point : {juce::Point<int>(10, rig.rack->getHeight() - 10),
                             juce::Point<int>(rig.rack->getWidth() / 2, rig.rack->getHeight() / 2),
                             juce::Point<int>(panel.cardBounds().getCentre())})
        CHECK(rig.rack->getComponentAt(point) != &panel);
    CHECK(rig.rack->topBar().cutsCounter().getTitle().contains("Abrir el panel"));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws153 widget panel: opening another layer or changing mode closes it, by every route",
                 "[ws153][widget][panel][layers]")
{
    for (const auto d : kDensities)
    {
        INFO((d == Density::Touch ? "tactil" : "normal"));
        const auto openPanel = [&](Rig& rig)
        {
            rig.publish(threeCuts(), threeCutsLog());
            rig.tapCounter();
            REQUIRE(rig.rack->cutsPanel().isOpen());
        };
        {
            Rig rig(d); // el bloque del cue abre Cues (el caso de la QA)
            openPanel(rig);
            tap(*hitAt(*rig.rack, rig.rack->topBar().snapshotBlock()));
            CHECK(rig.rack->snapshotsVisible());
            requirePanelGone(rig);
            rig.rack->showSnapshots(false); // al cerrar Cues el primer toque llega a lo que hay debajo
            requirePanelGone(rig);
        }
        for (const auto mode : {Mode::Rack, Mode::Chain, Mode::Cues, Mode::Channels, Mode::Mapping})
        {
            Rig rig(d); // cambio de pestaña de modo (también al tocar la que ya está activa)
            openPanel(rig);
            rig.rack->modeBar().modeButton(mode).onClick();
            requirePanelGone(rig);
        }
        {
            Rig rig(d); // pantalla de un plugin
            openPanel(rig);
            const auto& st = rig.engine->state();
            REQUIRE_FALSE(st.channels.empty());
            REQUIRE_FALSE(st.channels.front().slots.empty());
            rig.rack->showPluginScreen(true, st.channels.front().slots.front().id);
            CHECK(rig.rack->pluginScreenVisible());
            requirePanelGone(rig);
        }
        {
            Rig rig(d); // biblioteca de plugins
            openPanel(rig);
            rig.rack->modeBar().libraryButton().onClick();
            requirePanelGone(rig);
        }
        {
            Rig rig(d); // Ajustes: el icono y la apertura desde fuera
            openPanel(rig);
            rig.rack->modeBar().settingsButton().onClick();
            requirePanelGone(rig);
            openPanel(rig);
            rig.rack->setSettingsOpen(true);
            requirePanelGone(rig);
        }
        {
            Rig rig(d); // paleta de comandos
            openPanel(rig);
            rig.rack->modeBar().paletteButton().onClick();
            requirePanelGone(rig);
        }
        {
            Rig rig(d); // la vista de Canales › Dispositivo (desde el propio consejo)
            rig.useAsio();
            openPanel(rig);
            rig.rack->cutsPanel().deviceButton().onClick();
            requirePanelGone(rig);
            CHECK(rig.rack->currentView() == RackView::MainView::Io);
        }
    }
}
