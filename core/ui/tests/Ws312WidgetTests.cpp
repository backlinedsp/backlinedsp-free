// WS-312 (m): nombres accesibles y textos de los widgets de Ajustes, Canales › Dispositivo (pantalla I/O), el panel de
// cortes y el panel de emparejamiento de tablets, en `es` (iguales que antes), en `qps-ploc` (entre ⟦ ⟧) y en `en`.
// Widgets JUCE sin ventana sobre MockEngine: nada en el escritorio, ninguna entrada simulada, ningún dispositivo de
// audio ni MIDI, ningún enumerador real. Cada test fija el idioma ANTES de construir las vistas (los textos se leen al
// construir) y lo devuelve a `es`. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace i18n = backlinedsp::i18n;

#ifndef BACKLINEDSP_RACK_FIXTURE
#define BACKLINEDSP_RACK_FIXTURE ""
#endif

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct LanguageGuard
{
    LanguageGuard()
    {
        i18n::resetForTests(); // cada caso parte de `es` explícito
        i18n::setLanguage("es");
    }
    ~LanguageGuard()
    {
        i18n::resetForTests();
    }
};

juce::String u(const char* utf8)
{
    return juce::String::fromUTF8(utf8);
}

bool wrapped(const juce::String& text)
{
    INFO(text);
    return text.startsWith(u("\xE2\x9F\xA6")) && text.endsWith(u("\xE2\x9F\xA7"));
}

std::unique_ptr<MockEngine> makeEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    return engine;
}

/// Nombres accesibles, descripciones y textos de botón del árbol de componentes.
struct Texts
{
    std::vector<juce::String> titles, texts;
    [[nodiscard]] bool hasTitle(const juce::String& wanted) const
    {
        return std::find(titles.begin(), titles.end(), wanted) != titles.end();
    }
    [[nodiscard]] bool hasText(const juce::String& wanted) const
    {
        return std::find(texts.begin(), texts.end(), wanted) != texts.end();
    }
};

void collectInto(juce::Component& root, Texts& out)
{
    if (root.getTitle().isNotEmpty())
        out.titles.push_back(root.getTitle());
    if (auto* b = dynamic_cast<WsButton*>(&root))
        out.texts.push_back(b->text());
    if (auto* b = dynamic_cast<IconButton*>(&root))
        out.texts.push_back(b->text());
    for (auto* child : root.getChildren())
        collectInto(*child, out);
}

Texts collect(juce::Component& root)
{
    Texts out;
    collectInto(root, out);
    return out;
}

AppShellOptions shellOptions()
{
    AppShellOptions o;
    o.density = Density::Normal;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}

struct ShellRig
{
    ShellRig() : mock(makeEngine()), shell(*mock, shellOptions())
    {
        shell.setSize(1280, 760);
        shell.setPairingTokenProvider([] { return std::string("0f1e2d3c4b5a69788796a5b4c3d2e1f0"); });
        shell.onSetLan = [](bool) { return CommandResult::Ok; };
        shell.refresh(0);
        shell.rack().modeBar().settingsButton().onClick();
    }
    std::unique_ptr<MockEngine> mock;
    AppShell shell;
};

/// Todas las claves de la lista, vistas con `tr`, están entre los textos (o los nombres) recogidos.
void expectKeys(const Texts& got, const std::vector<const char*>& textKeys, const std::vector<const char*>& titleKeys)
{
    for (const char* key : textKeys)
    {
        INFO(key);
        CHECK(got.hasText(tr(key)));
    }
    for (const char* key : titleKeys)
    {
        INFO(key);
        CHECK(got.hasTitle(tr(key)));
    }
}

const std::vector<const char*> kMidiTexts = {"app.settings.midi.none", "app.settings.midi.scan",
                                             "app.settings.midi.openMapping", "app.settings.close"};
const std::vector<const char*> kAppearanceTexts = {"app.settings.density.compact",
                                                   "app.settings.density.normal",
                                                   "app.settings.density.touch",
                                                   "app.theme.dark",
                                                   "app.theme.light",
                                                   "app.theme.estudio",
                                                   "app.theme.escenario",
                                                   "app.theme.consolaV2",
                                                   "app.settings.textScale.large",
                                                   "app.settings.textScale.xlarge",
                                                   "app.settings.option.yes",
                                                   "app.settings.option.no"};
const std::vector<const char*> kDataTexts = {"app.settings.data.copyPath", "app.settings.data.openNotices",
                                             "app.settings.diagnostics.export", "app.settings.diagnostics.saveAs"};

void checkSettingsSections(ShellRig& rig)
{
    auto& settings = rig.shell.settings();
    settings.setSection(SettingsSection::Midi);
    expectKeys(collect(settings), kMidiTexts, {"app.settings.title"});
    settings.setSection(SettingsSection::Tablet);
    expectKeys(collect(settings), {"app.settings.tablet.openPairing"}, {});
    settings.setSection(SettingsSection::Appearance);
    expectKeys(collect(settings), kAppearanceTexts, {});
    settings.setSection(SettingsSection::Data);
    expectKeys(collect(settings), kDataTexts, {});
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws312 m es: Ajustes sigue diciendo lo mismo que antes", "[ws312][widgets]")
{
    const LanguageGuard guard;
    ShellRig rig;
    auto& settings = rig.shell.settings();
    settings.setSection(SettingsSection::Midi);
    auto texts = collect(settings);
    CHECK(texts.hasTitle(u("Ajustes")));
    for (const char* text :
         {"Ninguno", "Buscar dispositivos", "Abrir Mapping", "Cerrar", "MIDI", "Tablet", "Apariencia", "Plugins"})
        CHECK(texts.hasText(u(text)));
    CHECK(texts.hasText(u("Datos y sesión")));
    settings.setSection(SettingsSection::Tablet);
    CHECK(collect(settings).hasText(u("Abrir emparejamiento de tablets")));
    settings.setSection(SettingsSection::Appearance);
    texts = collect(settings);
    for (const char* text : {"Compacto", "Normal", "Táctil", "Clásico oscuro", "Clásico claro", "Estudio", "Escenario",
                             "Consola (v2)", "Grande", "Muy grande", "Sí", "No"})
        CHECK(texts.hasText(u(text)));
    settings.setSection(SettingsSection::Data);
    texts = collect(settings);
    for (const char* text :
         {"Copiar ruta", "Ver avisos de terceros", "Exportar informe de diagnóstico", "Guardar como…"})
        CHECK(texts.hasText(u(text)));
    checkSettingsSections(rig);
}

TEST_CASE_METHOD(JuceFixture, "ws312 m qps-ploc: Ajustes sale entre corchetes de pseudotraduccion", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    ShellRig rig;
    checkSettingsSections(rig);
    auto& settings = rig.shell.settings();
    for (const auto section : {SettingsSection::Midi, SettingsSection::Tablet, SettingsSection::Appearance,
                               SettingsSection::Plugins, SettingsSection::Data})
    {
        REQUIRE(settings.sectionButton(section) != nullptr);
        CHECK(wrapped(settings.sectionButton(section)->text()));
    }
    // En Apariencia y Datos todos los botones son rótulos del catálogo: ninguno queda sin pseudotraducir.
    for (const auto section : {SettingsSection::Appearance, SettingsSection::Data})
    {
        settings.setSection(section);
        const auto texts = collect(settings);
        int checked = 0;
        for (const auto& text : texts.texts)
        {
            if (text.isEmpty())
                continue;
            CHECK(wrapped(text));
            ++checked;
        }
        CHECK(checked >= 8);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws312 m en: Ajustes sale en ingles", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    ShellRig rig;
    checkSettingsSections(rig);
    auto& settings = rig.shell.settings();
    settings.setSection(SettingsSection::Appearance);
    const auto texts = collect(settings);
    CHECK(texts.hasText(tr("app.settings.density.touch"))); // leído del catálogo
    CHECK_FALSE(texts.hasText(u("Táctil")));
    settings.setSection(SettingsSection::Midi);
    CHECK_FALSE(collect(settings).hasText(u("Buscar dispositivos")));
}

namespace
{
struct IoRig
{
    IoRig() : engine(makeEngine()), view(*engine, nullptr)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(1280, 720);
        view.refresh();
    }
    std::unique_ptr<MockEngine> engine;
    IoView view;
};

const std::vector<const char*> kIoTexts = {"app.io.back",
                                           "app.io.rescan",
                                           "app.io.detail",
                                           "app.io.reset",
                                           "app.io.loopback.button",
                                           "app.settings.diagnostics.export",
                                           "app.settings.diagnostics.saveAs"};
const std::vector<const char*> kIoTitles = {"app.io.title",
                                            "app.io.back.a11y",
                                            "app.io.rescan.a11y",
                                            "app.io.detail.a11y",
                                            "app.io.reset.a11y",
                                            "app.io.loopback.a11y",
                                            "app.io.loopback.cancel.a11y",
                                            "app.io.exportAs.a11y",
                                            "app.io.listen.pfl.a11y",
                                            "app.io.listen.afl.a11y",
                                            "app.io.patch.inputs.a11y",
                                            "app.io.patch.outputs.a11y",
                                            "app.settings.diagnostics.export"};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws312 m es: la pantalla de Dispositivo sigue diciendo lo mismo que antes",
                 "[ws312][widgets]")
{
    const LanguageGuard guard;
    IoRig rig;
    const auto texts = collect(rig.view);
    for (const char* text : {"Buscar de nuevo", "Ver detalle", "Poner a cero", "Medir latencia real",
                             "Exportar informe de diagnóstico", "Guardar como…"})
        CHECK(texts.hasText(u(text)));
    CHECK(texts.hasText(u("\xE2\x97\x82 Rack")));
    for (const char* title :
         {"I/O", "Volver al Rack", "Buscar dispositivos de nuevo", "Ver el detalle de cada dispositivo del tipo",
          "Poner a cero el contador de cortes de audio", "Medir latencia real con loopback",
          "Cancelar la medida de latencia", "Exportar informe de diagnóstico en otra carpeta",
          "Punto de escucha PFL, antes del fader", "Punto de escucha AFL, después del fader",
          "Matriz de entradas físicas a canales", "Matriz de canales a salidas físicas"})
        CHECK(texts.hasTitle(u(title)));
    expectKeys(texts, kIoTexts, kIoTitles);
}

TEST_CASE_METHOD(JuceFixture, "ws312 m qps-ploc: la pantalla de Dispositivo sale entre corchetes", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    IoRig rig;
    const auto texts = collect(rig.view);
    expectKeys(texts, kIoTexts, kIoTitles);
    for (const char* key : kIoTexts)
        CHECK(wrapped(tr(key)));
    for (const char* key : kIoTitles)
        CHECK(wrapped(tr(key)));
}

TEST_CASE_METHOD(JuceFixture, "ws312 m en: la pantalla de Dispositivo sale en ingles", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    IoRig rig;
    const auto texts = collect(rig.view);
    expectKeys(texts, kIoTexts, kIoTitles);
    CHECK(texts.hasText(tr("app.io.rescan"))); // leído del catálogo
    CHECK_FALSE(texts.hasText(u("Buscar de nuevo")));
}

namespace
{
constexpr std::int64_t kNow = 1'800'000'000'000;

CutEntry cutEntry(std::uint64_t seq, CutKind kind, std::int64_t agoMs, double valueMs)
{
    CutEntry e;
    e.seq = seq;
    e.type = CutEntryType::Cut;
    e.kind = kind;
    e.valueMs = kind == CutKind::Driver ? 0.0 : valueMs;
    e.periodMs = 5.333;
    e.msSinceStreamStart = 220'000.0;
    e.atMs = kNow - agoMs;
    e.wallTimeMs = kNow - agoMs;
    e.wallTime = "2026-11-12T21:07:42.000+01:00";
    return e;
}

CutsSummary threeCuts()
{
    CutsSummary s;
    s.known = true;
    s.overload = 1;
    s.late = 2;
    s.total = 3;
    s.startup = 1;
    s.since.emplace();
    s.since->wallTimeMs = kNow - 600'000;
    s.since->wallTime = "2026-11-12T21:04:00.000+01:00";
    s.last = cutEntry(5, CutKind::Late, 12'000, 23.0);
    s.lastSeq = 5;
    return s;
}

struct PanelRig
{
    PanelRig()
    {
        root.setSize(1366, 768);
        root.addChildComponent(panel);
        panel.setBounds(root.getLocalBounds());
        panel.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
        panel.setClock([] { return kNow; });
        CortesContext ctx;
        ctx.backend = "ASIO";
        ctx.engine = EngineState::Running;
        ctx.bufferSize = 128;
        ctx.bufferSizes = {64, 128, 256};
        ctx.sampleRate = 48000.0;
        panel.setState(threeCuts(), ctx);
        CutsLog log;
        CutsLogReply reply;
        reply.entries = {cutEntry(3, CutKind::Overload, 300'000, 31.0), cutEntry(5, CutKind::Late, 12'000, 23.0)};
        reply.lastSeq = 5;
        cuts::mergeLog(log, reply);
        panel.setLog(log);
        panel.open({1066, 4, 120, 44});
    }
    juce::Component root;
    CortesPanel panel;
};

const std::vector<const char*> kCutsBodyKeys = {"app.cuts.panel.notSummed",          "app.cuts.panel.mostFrequent",
                                                "app.cuts.panel.excludedHeader",     "app.cuts.excluded.startup",
                                                "app.cuts.excluded.startupSentence", "app.cuts.panel.tryFirst",
                                                "app.cuts.panel.historyHeader",      "app.cuts.panel.historyNote",
                                                "app.cuts.cause.overload",           "app.cuts.causeSentence.late"};
const std::vector<const char*> kCutsButtonKeys = {"app.cuts.reset",
                                                  "app.cuts.export",
                                                  "app.cuts.copy",
                                                  "app.cuts.panel.close",
                                                  "app.cuts.filter.sinceReset",
                                                  "app.cuts.filter.cutsOnly",
                                                  "app.cuts.filter.all"};

void checkCutsPanel(PanelRig& rig)
{
    const auto body = rig.panel.bodyText();
    for (const char* key : kCutsBodyKeys)
    {
        INFO(key);
        CHECK(body.contains(tr(key)));
    }
    CHECK(rig.panel.resetButton().text() == tr("app.cuts.reset"));
    CHECK(rig.panel.exportButton().text() == tr("app.cuts.export"));
    CHECK(rig.panel.copyButton().text() == tr("app.cuts.copy"));
    CHECK(rig.panel.closeButton().text() == tr("app.cuts.panel.close"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::SinceReset).text() == tr("app.cuts.filter.sinceReset"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::CutsOnly).text() == tr("app.cuts.filter.cutsOnly"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::All).text() == tr("app.cuts.filter.all"));
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws312 m es: el panel de cortes sigue diciendo lo mismo que antes", "[ws312][widgets]")
{
    const LanguageGuard guard;
    PanelRig rig;
    const auto body = rig.panel.bodyText();
    for (const char* text :
         {"Los cortes de los primeros 2 s y los parones del sistema no se suman aquí (ver abajo).", "la más frecuente",
          "No cuentan en el total", "Al arrancar el audio",
          "Es normal algún corte en los 2 primeros segundos tras abrir el dispositivo; no se cuentan.",
          "Qué probar primero", "Historial", "Los últimos 200 sucesos; se guardan aunque pongas a cero.",
          "cortes de audio", "Windows llamó tarde al audio", "Se guardan en el historial.",
          "desde que se abrió el audio, a las 21:04", "Último: hace 12 s · Windows llamó tarde · 23 ms"})
    {
        INFO(text);
        CHECK(body.contains(u(text)));
    }
    CHECK(rig.panel.resetButton().text() == u("Poner a cero"));
    CHECK(rig.panel.exportButton().text() == u("Exportar informe"));
    CHECK(rig.panel.copyButton().text() == u("Copiar"));
    CHECK(rig.panel.closeButton().text() == u("Cerrar"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::SinceReset).text() == u("Desde el último cero"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::CutsOnly).text() == u("Sólo cortes"));
    CHECK(rig.panel.filterButton(cuts::HistoryFilter::All).text() == u("Todo"));
    checkCutsPanel(rig);
}

TEST_CASE_METHOD(JuceFixture, "ws312 m qps-ploc: el panel de cortes sale entre corchetes", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("qps-ploc"));
    PanelRig rig;
    checkCutsPanel(rig);
    CHECK(wrapped(rig.panel.resetButton().text()));
    CHECK(wrapped(rig.panel.closeButton().text()));
    CHECK(wrapped(rig.panel.filterButton(cuts::HistoryFilter::All).text()));
}

TEST_CASE_METHOD(JuceFixture, "ws312 m en: el panel de cortes sale en ingles", "[ws312][widgets]")
{
    const LanguageGuard guard;
    REQUIRE(i18n::setLanguage("en"));
    PanelRig rig;
    checkCutsPanel(rig);
    CHECK(rig.panel.resetButton().text() != u("Poner a cero"));
    CHECK_FALSE(rig.panel.bodyText().contains(u("Qué probar primero")));
}

TEST_CASE_METHOD(JuceFixture, "ws312 m: el panel de emparejamiento de tablets usa el catalogo", "[ws312][widgets]")
{
    const LanguageGuard guard;
    for (const char* lang : {"es", "qps-ploc", "en"})
    {
        REQUIRE(i18n::setLanguage(lang));
        ShellRig rig;
        rig.shell.settings().setSection(SettingsSection::Tablet);
        REQUIRE(rig.shell.settings().pairingButton() != nullptr);
        rig.shell.settings().pairingButton()->onClick();
        REQUIRE(rig.shell.pairingVisible());
        const auto texts = collect(rig.shell.pairing());
        INFO(lang);
        CHECK(texts.hasText(tr("app.pairing.close")));
        CHECK(texts.hasTitle(tr("app.pairing.title")));
        if (std::string(lang) == "es")
        {
            CHECK(texts.hasText(u("Cerrar")));
            CHECK(texts.hasTitle(u("Tablets y remoto web")));
        }
        if (std::string(lang) == "qps-ploc")
            CHECK(wrapped(tr("app.pairing.title")));
    }
}
