// WS-223 (a), adaptado en WS-253 (a): textos de varias líneas en los avisos. Las cajas flotantes (NoticeStack y el
// aviso de la shell) ya no existen: los mismos textos largos se enseñan ahora en las FILAS de la lista de avisos
// (NoticePanel), que los reparte en las líneas que hagan falta sin cortarlos, y en la LÍNEA DE MOTIVO de la franja de
// modos (una línea, cortada con «…» y con el texto entero como nombre accesible; sus pruebas están en
// Ws253aWidgetTests). Widgets JUCE sin ventana: sin escritorio real, sin dispositivos y sin entrada simulada: los
// toques son las mismas llamadas que hacen los widgets. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "AlertsProbe.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/TypeScale.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/NoticeLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <string>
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
    /// Las fuentes de la app se cargan la primera vez que un componente de diseño se estiliza; las pruebas miden con
    /// `FontRegistry` antes de crear ninguno, así que se cargan aquí (si no, miden con la del sistema y reparten otro
    /// texto).
    JuceFixture()
    {
        FontRegistry::instance().ensureLoaded();
    }
};

const char* const kWords[] = {"sesion", "canal", "plugin", "ruteo", "ganancia", "envio",  "cue",     "entrada",
                              "salida", "motor", "nivel",  "aviso", "cambio",   "ajuste", "version", "guardado"};

/// Un texto de `n` palabras de relleno, sin acentos para no depender de la fuente.
std::string filler(int n)
{
    std::string out;
    for (int i = 0; i < n; ++i)
        out += (i ? " " : "") + std::string(kWords[static_cast<std::size_t>(i) % std::size(kWords)]);
    return out;
}

std::string joined(const std::vector<std::string>& lines)
{
    std::string out;
    for (const auto& l : lines)
        out += (out.empty() ? "" : " ") + l;
    return out;
}

constexpr Density kDensities[] = {Density::Normal, Density::Touch};

NoticePanel& openList(NoticePanel& panel, Density d, TextScale scale, std::vector<NoticePanelRow> rows)
{
    panel.setStyle(ThemeMode::Dark, d, scale);
    panel.setSize(1366, 768);
    panel.setAnchor(120, 1300);
    panel.open(NoticePanel::Kind::List, "Avisos", std::move(rows));
    return panel;
}

NoticePanelRow row(const std::string& key, const std::string& text, const std::string& action = {})
{
    NoticePanelRow r;
    r.key = key;
    r.label = "21:04";
    r.text = text;
    r.action = action;
    return r;
}
} // namespace

TEST_CASE_METHOD(
    JuceFixture,
    "ws223 widget: list rows of one, few and many lines keep their text whole and grow, never cut or squeezed",
    "[ws223][widgets][notices]")
{
    for (const auto d : kDensities)
        for (const auto scale : {TextScale::Normal, TextScale::Large})
        {
            NoticePanel panel;
            const std::vector<std::string> texts{filler(3), filler(14), filler(40), filler(120)};
            std::vector<NoticePanelRow> rows;
            for (std::size_t i = 0; i < texts.size(); ++i)
                rows.push_back(row("k" + std::to_string(i), texts[i]));
            openList(panel, d, scale, rows);
            INFO(densityName(d) << " texto " << static_cast<int>(scale));
            REQUIRE(panel.rowCount() == 4);
            std::size_t previousLines = 0;
            int previousHeight = 0;
            for (int i = 0; i < 4; ++i)
            {
                const auto lines = panel.rowLines(i);
                // Ninguna palabra se pierde ni se acorta, ni hay «…»: la lista enseña el texto ENTERO.
                CHECK(joined(lines) == texts[static_cast<std::size_t>(i)]);
                CHECK(joined(lines).find("\xE2\x80\xA6") == std::string::npos);
                // Más texto = más líneas (o las mismas) y fila más alta (o igual); nunca más baja.
                CHECK(lines.size() >= previousLines);
                CHECK(panel.rowBounds(i).getHeight() >= previousHeight);
                previousLines = lines.size();
                previousHeight = panel.rowBounds(i).getHeight();
                // Una fila nunca es más baja que un objetivo tocable.
                CHECK(panel.rowBounds(i).getHeight() >= layoutFor(d, scale).ctl);
            }
            CHECK(panel.rowLines(3).size() > panel.rowLines(0).size());
            CHECK(panel.rowBounds(3).getHeight() > panel.rowBounds(0).getHeight());
            // La lista nunca sale de la ventana: con tanto texto se desplaza.
            CHECK(panel.getLocalBounds().contains(panel.cardBounds()));
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223 widget: a 2000 character entry is laid out quickly in the list and keeps its whole text",
                 "[ws223][widgets][notices]")
{
    for (const auto d : kDensities)
    {
        std::string text;
        while (text.size() < 2000)
            text += "palabra ";
        NoticePanel panel;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        openList(panel, d, TextScale::Normal, {row("largo", text, "Accion"), row("corto", "Hecho")});
        for (int i = 0; i < 20; ++i) // la lista se recoloca en cada cambio de filas: el reparto no debe costar
            panel.setRows({row("largo", text, "Accion"), row("corto", "Hecho")});
        const auto elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        INFO(densityName(d) << " " << elapsed << " ms");
        CHECK(elapsed < 1500.0);
        std::string expected = text;
        while (!expected.empty() && expected.back() == ' ')
            expected.pop_back();
        CHECK(joined(panel.rowLines(0)) == expected); // entero (sin «…»)
        CHECK(panel.rowLines(0).size() > 20);
        CHECK(panel.getLocalBounds().contains(panel.cardBounds()));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223 widget: a list entry acts with its button, a real component, and nothing closes by itself",
                 "[ws223][widgets][notices][sticky]")
{
    for (const auto d : kDensities)
    {
        const auto m = layoutFor(d, TextScale::Normal);
        NoticePanel panel;
        std::vector<std::string> acted;
        int closed = 0;
        panel.onAction = [&](const std::string& key) { acted.push_back(key); };
        panel.onClose = [&] { ++closed; };
        openList(panel, d, TextScale::Normal,
                 {row("load", "Al abrir la sesion se corrigieron 3 cosas.", "Ver detalles"), row("ui", "Otro aviso")});
        INFO(densityName(d));
        auto* action = panel.actionButton(0);
        REQUIRE(action != nullptr);
        CHECK(panel.actionButton(1) == nullptr);
        CHECK(panel.rowCloseButton(0) == nullptr); // sin «✕» por fila (WS-253 a)
        // Componente de verdad: hijo visible, con foco de teclado y nombre accesible.
        CHECK(action->isVisible());
        CHECK(action->getWantsKeyboardFocus());
        CHECK(action->isAccessible());
        CHECK(action->getTitle() == "Ver detalles");
        // Objetivo tocable y dentro de su fila.
        CHECK(action->getHeight() >= m.ctl);
        CHECK(action->getWidth() >= m.ctl);
        CHECK(action->contentFits());
        CHECK(panel.rowBounds(0).contains(panel.getLocalArea(action, action->getLocalBounds())));
        // Intro y Espacio activan la acción, que no cierra la lista ni quita la fila: lo decide quien la publicó.
        CHECK(action->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
        CHECK(action->keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        REQUIRE(acted.size() == 2);
        CHECK(acted[0] == "load");
        CHECK(panel.isOpen());
        CHECK(panel.rowCount() == 2);
        CHECK(closed == 0);
        // Tocar dentro de la tarjeta no la cierra; tocar fuera, sí (y avisa una sola vez).
        CHECK_FALSE(panel.tapOutside(panel.cardBounds().getCentre()));
        CHECK(panel.isOpen());
        CHECK(panel.tapOutside({5, 700}));
        CHECK_FALSE(panel.isOpen());
        CHECK(closed == 1);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws223 widget: destroying the list with rows rebuilt and a pending cleanup calls nothing afterwards",
                 "[ws223][widgets][notices][sticky]")
{
    int closed = 0;
    int acted = 0;
    {
        auto panel = std::make_unique<NoticePanel>();
        panel->onClose = [&] { ++closed; };
        panel->onAction = [&](const std::string&) { ++acted; };
        openList(*panel, Density::Normal, TextScale::Normal,
                 {row("a", filler(40), "Guardar informe"), row("b", filler(41), "Guardar informe"), row("c", "Corto")});
        panel->actionButton(1)->onClick();
        CHECK(acted == 1);
        // Rehacer las filas deja los botones viejos «retirados» esperando su borrado diferido.
        panel->setRows({row("a", filler(40), "Guardar informe")});
    } // se destruye con un callAsync pendiente
    juce::MessageManager::getInstance()->runDispatchLoopUntil(100);
    CHECK(closed == 0);
    CHECK(acted == 1);
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws223 widget: the shell with the list open can be destroyed after an action without touching anything",
    "[ws223][widgets][notices][sticky]")
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    REQUIRE(
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error));
    {
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        auto shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 768);
        shell->setInputsProvider([] { return ShellInputs{ConnectionStatus::Connected, true, {}}; });
        shell->postAlert("a", "Primer aviso", "Hacer algo");
        shell->postAlert("b", "Segundo aviso");
        alertsprobe::AlertsProbe probe(*shell);
        REQUIRE(probe.count() == 2);
        REQUIRE(probe.actionOf("a") != nullptr); // abre la lista
        shell->postAlert("c", "Tercero");        // la lista se rehace con una fila más (botones retirados)
        shell->closeAlertList();
    } // se destruye con trabajo diferido pendiente
    juce::MessageManager::getInstance()->runDispatchLoopUntil(100);
    SUCCEED();
}
