// WS-079: pantalla de plugin v2 con widgets JUCE sin ventana sobre MockEngine: jerarquía Clave / grupos plegables,
// rejilla por ancho, búsqueda, A/B en bloque, "Escuchar sin plugin", cabecera de identidad, SHOW, objetivos táctiles y
// auditoría de solapes a tres escalas de texto. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using Catch::Approx;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

/// Devuelve el tamaño de texto global a Normal al salir, pase lo que pase.
struct ScaleGuard
{
    ~ScaleGuard()
    {
        setCurrentTextScale(TextScale::Normal);
    }
};

std::unique_ptr<MockEngine> demoEngine()
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok =
        MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

struct Screen
{
    explicit Screen(LibraryPrefs* prefs, std::uint32_t plugin = 3, Density d = Density::Normal, int width = 1280,
                    ThemeMode mode = ThemeMode::Dark)
        : engine(demoEngine()), view(*engine)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(width, d == Density::Touch ? 900 : 800);
        engine->setHasEditor(PluginId{plugin}, false); // WS-113: la lista genérica es el respaldo sin editor
        engine->setPluginListenPublished(true);        // WS-220 (b): el motor publica `listenBypass` (como el actual)
        engine->setListener([this](const RackChange&) { view.refresh(); });
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.setLibraryPrefs(prefs);
        view.showPlugin(PluginId{plugin});
    }
    ParamControl* controlOf(const juce::String& displayName)
    {
        for (int i = 0; i < view.paramList().controlCount(); ++i)
        {
            auto* c = view.paramList().control(i);
            if (juce::String::fromUTF8(c->row().displayName.c_str()) == displayName)
                return c;
        }
        return nullptr;
    }
    /// Se aleja del plugin mostrado (siguiente o, si es el ultimo, anterior) y devuelve cómo volver a él.
    std::function<bool()> goAway()
    {
        if (view.state().next)
        {
            REQUIRE(view.goNext());
            return [this] { return view.goPrevious(); };
        }
        REQUIRE(view.goPrevious());
        return [this] { return view.goNext(); };
    }
    std::optional<ParamView> paramNamed(const std::string& fullName) const
    {
        for (const auto& p : engine->pluginDetail(view.plugin()).params)
            if (p.name == fullName)
                return p;
        return std::nullopt;
    }
    float valueOf(const std::string& fullName) const
    {
        const auto p = paramNamed(fullName);
        REQUIRE(p.has_value());
        return p->value;
    }
    /// Mueve un parámetro como lo haría un arrastre del usuario (gesto completo).
    void move(const std::string& fullName, float value)
    {
        const auto p = paramNamed(fullName);
        REQUIRE(p.has_value());
        REQUIRE(engine->paramGesture({view.plugin(), p->id}, GesturePhase::Begin) == CommandResult::Ok);
        REQUIRE(engine->setParam({view.plugin(), p->id}, value) == CommandResult::Ok);
        REQUIRE(engine->paramGesture({view.plugin(), p->id}, GesturePhase::End) == CommandResult::Ok);
    }
    bool bypassed() const ///< el bypass GUARDADO en la sesión
    {
        return view.state().bypass;
    }
    bool listened() const ///< WS-220 (b): el motor la publica encendida (`plugins.<id>.listenBypass`)
    {
        return view.state().listenBypass;
    }
    int sectionOf(const juce::String& label) const
    {
        auto& list = const_cast<PluginScreen&>(view).paramList();
        for (int i = 0; i < list.sectionCount(); ++i)
            if (list.sectionLabel(i) == label)
                return i;
        return -1;
    }

    std::unique_ptr<MockEngine> engine;
    PluginScreen view;
    juce::String status;
};

int visibleKeyCards(PluginScreen& view)
{
    int n = 0;
    for (int i = 0; i < view.paramList().controlCount(); ++i)
    {
        const auto* c = view.paramList().control(i);
        if (c->form() == ParamForm::Card && c->isVisible())
            ++n;
    }
    return n;
}

bool disjoint(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.intersects(b);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws079 widget: sin perfil no hay Clave y solo el primer grupo va abierto",
                 "[ws079][widget][hierarchy]")
{
    Screen s(nullptr);
    auto& list = s.view.paramList();
    REQUIRE(list.sectionCount() == 2); // «General» y «Banda 1»
    CHECK_FALSE(list.sectionIsKey(0));
    CHECK_FALSE(list.sectionIsKey(1));
    CHECK(list.sectionLabel(0) == "General");
    CHECK(list.sectionIsOpen(0));
    CHECK_FALSE(list.sectionIsOpen(1));
    CHECK(s.controlOf("Entrada")->isVisible());
    CHECK_FALSE(s.controlOf("Frecuencia")->isVisible()); // dentro de «Banda 1», plegada
    CHECK(visibleKeyCards(s.view) == 0);
    CHECK(list.controlCount() == 9); // todos los controles existen aunque esten plegados
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: con perfil la Clave son tarjetas grandes y los grupos empiezan plegados",
                 "[ws079][widget][hierarchy]")
{
    LibraryPrefs prefs;
    Screen s(&prefs);
    auto& list = s.view.paramList();
    REQUIRE(list.sectionCount() >= 2);
    CHECK(list.sectionIsKey(0));
    CHECK(list.sectionLabel(0) == "Clave");
    CHECK(list.sectionIsOpen(0));
    const int keys = static_cast<int>(s.view.state().keyParams.size());
    REQUIRE(keys >= 2);
    CHECK(visibleKeyCards(s.view) == keys);
    for (int i = 1; i < list.sectionCount(); ++i)
        CHECK_FALSE(list.sectionIsOpen(i));

    const auto lm = layoutFor(Density::Normal, TextScale::Normal);
    for (int i = 0; i < keys; ++i)
    {
        const auto* card = list.control(i);
        CHECK(card->form() == ParamForm::Card);
        CHECK(card->row().key);
        CHECK(card->getHeight() == ParamControl::cardHeight(lm));
        CHECK(card->getHeight() >= 3 * lm.ctl); // nombre, valor y slider, cada uno de objetivo tactil
        CHECK(card->pinEnabled());
        CHECK(card->sliderBounds().getHeight() >= lm.ctl);
        CHECK(card->valueBounds().getHeight() >= lm.ctl);
        CHECK(card->pinBounds().getWidth() >= lm.ctl);
        CHECK(card->pinBounds().getHeight() >= lm.ctl);
    }
    CHECK(s.view.paramList().sectionHeader(0)->info().contains("por defecto"));
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: la rejilla de Clave pasa de 2 a 4 columnas segun el ancho",
                 "[ws079][widget][grid]")
{
    LibraryPrefs prefs;
    int previous = 0;
    for (const int width : {620, 900, 1280})
    {
        Screen s(&prefs, 3, Density::Normal, width);
        auto& list = s.view.paramList();
        const int cols = list.keyColumns();
        INFO(width);
        CHECK(cols >= kKeyColumnsMin);
        CHECK(cols <= kKeyColumnsMax);
        CHECK(cols >= previous);
        previous = cols;

        // Tarjetas dentro del ancho y sin tocarse
        std::vector<juce::Rectangle<int>> cards;
        for (int i = 0; i < list.controlCount(); ++i)
            if (list.control(i)->form() == ParamForm::Card && list.control(i)->isVisible())
                cards.push_back(list.control(i)->getBounds());
        for (std::size_t a = 0; a < cards.size(); ++a)
        {
            CHECK(cards[a].getRight() <= list.getWidth());
            CHECK(cards[a].getX() >= 0);
            for (std::size_t b = a + 1; b < cards.size(); ++b)
                CHECK(disjoint(cards[a], cards[b]));
        }
    }
    {
        Screen s(&prefs, 3, Density::Normal, 620);
        CHECK(s.view.paramList().keyColumns() == 2);
    }
    {
        Screen s(&prefs, 3, Density::Normal, 1280);
        CHECK(s.view.paramList().keyColumns() == 4);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: la busqueda deja las coincidencias, despliega el grupo y resalta",
                 "[ws079][widget][search]")
{
    LibraryPrefs prefs;
    Screen s(&prefs, 3);
    auto& list = s.view.paramList();
    const int before = list.visibleControlCount();

    s.view.setSearch("ATAQUE"); // sin mayusculas: solo existe en «Banda 1», plegada por defecto
    CHECK(list.matchCount() == 1);
    CHECK(list.visibleControlCount() == 1);
    CHECK(s.controlOf("Ataque")->isVisible());
    CHECK(s.controlOf("Ataque")->highlighted());
    CHECK(list.sectionIsOpen(s.sectionOf("Banda 1")));
    CHECK(s.view.clearSearchButton().isVisible());
    CHECK_FALSE(s.controlOf("Entrada")->isVisible());

    s.view.setSearch(juce::String::fromUTF8("reducci\xC3\xB3n")); // con tilde
    CHECK(list.matchCount() == 1);
    CHECK(s.controlOf(juce::String::fromUTF8("Reducci\xC3\xB3n"))->isVisible());

    s.view.setSearch("zzz");
    CHECK(list.matchCount() == 0);
    CHECK(list.visibleControlCount() == 0);

    s.view.setSearch({}); // vuelve todo como estaba, incluidos los grupos plegados
    CHECK(list.visibleControlCount() == before);
    CHECK_FALSE(list.sectionIsOpen(s.sectionOf("Banda 1")));
    CHECK_FALSE(s.view.clearSearchButton().isVisible());
    CHECK_FALSE(s.controlOf("Ataque")->highlighted());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: un grupo se abre y se cierra y Abrir todo los abre todos",
                 "[ws079][widget][groups]")
{
    LibraryPrefs prefs;
    Screen s(&prefs, 3);
    auto& list = s.view.paramList();
    const int band = s.sectionOf("Banda 1");
    REQUIRE(band > 0);
    const int heightClosed = list.idealHeight(list.getWidth());
    CHECK_FALSE(s.controlOf("Ataque")->isVisible());

    REQUIRE(list.toggleSection(band));
    CHECK(list.sectionIsOpen(band));
    CHECK(list.sectionHeader(band)->isOpen());
    CHECK(s.controlOf("Ataque")->isVisible());
    CHECK(list.idealHeight(list.getWidth()) > heightClosed); // el alto de la lista crece con las filas
    CHECK_FALSE(list.toggleSection(0));                      // la Clave no se pliega

    REQUIRE(list.toggleSection(band));
    CHECK_FALSE(s.controlOf("Ataque")->isVisible());

    CHECK(s.view.openAllButton().isVisible());
    CHECK(s.view.openAllButton().text() == "Abrir todo");
    s.view.openAllButton().onClick();
    CHECK(list.allOpen());
    CHECK(s.view.openAllButton().text() == "Cerrar todo");
    CHECK(s.controlOf("Ataque")->isVisible());
    s.view.openAllButton().onClick();
    CHECK_FALSE(list.sectionIsOpen(band));

    // Teclado: Intro en la cabecera alterna el grupo
    REQUIRE(list.sectionHeader(band)->keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    CHECK(list.sectionIsOpen(band));
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: lo abierto se recuerda por plugin al navegar", "[ws079][widget][groups]")
{
    LibraryPrefs prefs;
    Screen s(&prefs, 3);
    REQUIRE(s.view.paramList().toggleSection(s.sectionOf("Banda 1")));
    const auto back = s.goAway();
    CHECK(s.view.plugin().value != 3);
    REQUIRE(back());
    CHECK(s.view.plugin().value == 3);
    CHECK(s.view.paramList().sectionIsOpen(s.sectionOf("Banda 1")));
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: la zona del carril no pisa al nombre ni al valor",
                 "[ws079][widget][params]")
{
    LibraryPrefs prefs;
    Screen s(&prefs, 3);
    auto* card = s.view.paramList().control(0);
    REQUIRE(card->form() == ParamForm::Card);
    const auto grab = card->sliderBounds().expanded(layoutFor(Density::Normal, TextScale::Normal).gap, 0);
    CHECK(disjoint(grab, card->nameBounds()));
    CHECK(disjoint(grab, card->valueBounds()));
    CHECK(disjoint(card->pinBounds(), card->nameBounds()));
    // Tocar el carril con la accion de prueba si mueve el valor, hasta el extremo
    card->tapAt(card->sliderBounds().getRight());
    CHECK(card->row().param.value == Approx(1.0f));
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: A/B manda en bloque con todos los gestos abiertos antes del primer valor",
                 "[ws079][widget][ab]")
{
    Screen s(nullptr, 3);
    s.move("Entrada", 0.9f);
    s.move("Salida", 0.1f);
    REQUIRE(s.view.switchAb(AbSlot::B)); // nace B = copia del vivo (0.9 / 0.1)
    s.move("Entrada", 0.2f);
    s.move("Salida", 0.8f);

    std::size_t maxOpen = 0;
    int changes = 0;
    s.engine->setListener(
        [&](const RackChange& c)
        {
            if (!c.plugins.empty())
            {
                maxOpen = std::max(maxOpen, s.engine->openGestures().size());
                ++changes;
            }
            s.view.refresh();
        });
    REQUIRE(s.view.switchAb(AbSlot::A));
    CHECK(s.valueOf("Entrada") == Approx(0.9f).margin(0.01));
    CHECK(s.valueOf("Salida") == Approx(0.1f).margin(0.01));
    CHECK(maxOpen == 2);                     // los dos gestos se abren antes de mover ninguno
    CHECK(s.engine->openGestures().empty()); // y se cierran todos al terminar el bloque
    CHECK(changes >= 2);
    CHECK(s.view.abActive() == AbSlot::A);
    CHECK(s.view.abButton(AbSlot::A).isToggled());
    CHECK_FALSE(s.view.abButton(AbSlot::B).isToggled());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: A/B conserva dos juegos y cuenta las diferencias", "[ws079][widget][ab]")
{
    Screen s(nullptr, 3);
    CHECK_FALSE(s.view.abHasB());
    CHECK_FALSE(s.view.abChip().isVisible());
    s.move("Entrada", 0.7f);
    REQUIRE(s.view.switchAb(AbSlot::B));
    CHECK(s.view.abHasB());
    CHECK(s.view.abDifferences() == 0);
    CHECK(s.view.abChip().isVisible());
    CHECK(s.view.abChip().text() == "Iguales");

    s.move("Entrada", 0.3f);
    s.move("Banda 1|Ganancia", 0.97f);
    CHECK(s.view.abDifferences() == 2); // el vivo es B y A guardo otros dos valores
    REQUIRE(s.view.switchAb(AbSlot::A));
    CHECK(s.valueOf("Entrada") == Approx(0.7f).margin(0.01));
    CHECK(s.view.abDifferences() == 2);
    CHECK(s.view.abChip().text() == "2 difieren");
    REQUIRE(s.view.switchAb(AbSlot::B));
    CHECK(s.valueOf("Entrada") == Approx(0.3f).margin(0.01));
    CHECK(s.valueOf("Banda 1|Ganancia") == Approx(0.97f).margin(0.01));
    CHECK_FALSE(s.view.switchAb(AbSlot::B)); // ya es el activo

    // El medidor de reduccion (sólo lectura) no entra nunca en A/B
    CHECK(s.valueOf("Reducci\xC3\xB3n") == Approx(0.2f).margin(0.01));
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: copiar A a B iguala los dos juegos", "[ws079][widget][ab]")
{
    Screen s(nullptr, 3);
    s.move("Entrada", 0.8f);
    REQUIRE(s.view.switchAb(AbSlot::B));
    s.move("Entrada", 0.1f);
    CHECK(s.view.copyAToB()); // con B activo, el vivo pasa a ser A
    CHECK(s.valueOf("Entrada") == Approx(0.8f).margin(0.01));
    CHECK(s.view.abDifferences() == 0);
    CHECK(s.view.abChip().text() == "Iguales");
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: A/B es por plugin y no se guarda en la sesion", "[ws079][widget][ab]")
{
    Screen s(nullptr, 3);
    REQUIRE(s.view.switchAb(AbSlot::B));
    const auto back = s.goAway();
    CHECK(s.view.abActive() == AbSlot::A); // otro plugin: sin B
    CHECK_FALSE(s.view.abHasB());
    REQUIRE(back());
    CHECK(s.view.abActive() == AbSlot::B);
    CHECK(s.view.abHasB());
    // Otra pantalla sobre el mismo motor parte de cero: A/B vive en la UI
    PluginScreen other(*s.engine);
    other.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    other.setSize(1280, 800);
    other.showPlugin(PluginId{3});
    CHECK(other.abActive() == AbSlot::A);
    CHECK_FALSE(other.abHasB());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: en modo SHOW A/B y escuchar sin plugin siguen funcionando",
                 "[ws079][widget][show]")
{
    Screen s(nullptr, 3);
    REQUIRE(s.engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    REQUIRE(s.view.state().showMode);
    CHECK(s.view.showChip().isVisible());

    s.move("Entrada", 0.8f);
    REQUIRE(s.view.switchAb(AbSlot::B));
    s.move("Entrada", 0.2f);
    REQUIRE(s.view.switchAb(AbSlot::A));
    CHECK(s.valueOf("Entrada") == Approx(0.8f).margin(0.01));

    CHECK(s.view.listenPress());
    CHECK(s.listened()); // WS-220 (b): la escucha es la orden momentánea; no edita la sesión
    CHECK_FALSE(s.bypassed());
    s.view.listenRelease();
    CHECK_FALSE(s.listened());
    CHECK_FALSE(s.bypassed());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws079 widget: escuchar sin plugin mantiene el bypass mientras se pulsa y lo quita al soltar",
                 "[ws079][widget][listen]")
{
    Screen s(nullptr, 3);
    REQUIRE_FALSE(s.bypassed());
    CHECK(s.view.listenPress());
    CHECK(s.view.listening());
    CHECK(s.listened()); // el motor la recibe (con la rampa del bypass); WS-220 (b): el bypass guardado no cambia
    CHECK_FALSE(s.bypassed());
    CHECK(s.view.listenButton().held());
    CHECK(s.view.bypassChip().isVisible());
    CHECK(s.view.bypassChip().text() == "Escuchando sin plugin");
    s.view.listenRelease();
    CHECK_FALSE(s.view.listening());
    CHECK_FALSE(s.listened());
    CHECK_FALSE(s.bypassed()); // el estado guardado vuelve a donde estaba
    CHECK_FALSE(s.view.listenButton().held());
    CHECK_FALSE(s.view.bypassChip().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: escuchar sin plugin con el plugin ya en bypass no cambia nada",
                 "[ws079][widget][listen]")
{
    Screen s(nullptr, 3);
    s.view.toggleBypass();
    REQUIRE(s.bypassed());
    CHECK_FALSE(s.view.listenPress());
    CHECK(s.status.contains("bypass"));
    s.view.listenRelease();
    CHECK(s.bypassed());                           // soltar no le quita el bypass al usuario
    CHECK(s.engine->pluginListenOrders().empty()); // WS-220 (b): ni siquiera se manda la orden
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: navegar o cerrar mientras se escucha deja el plugin como estaba",
                 "[ws079][widget][listen]")
{
    Screen s(nullptr, 3);
    REQUIRE(s.view.listenPress());
    const auto back = s.goAway();
    CHECK_FALSE(s.view.listening());
    REQUIRE(back());
    CHECK(s.view.plugin().value == 3);
    CHECK_FALSE(s.bypassed());
    CHECK_FALSE(s.listened());
    CHECK_FALSE(s.engine->pluginListenHeld(PluginId{3})); // el motor ya no la mantiene

    REQUIRE(s.view.listenPress());
    s.view.close();
    s.view.refresh();
    CHECK_FALSE(s.view.listening());
    CHECK_FALSE(s.bypassed());
    CHECK_FALSE(s.listened());
    CHECK_FALSE(s.engine->pluginListenHeld(PluginId{3}));

    // Pulsacion por teclado (Espacio): mantiene hasta soltar
    CHECK(s.view.listenButton().keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
    CHECK(s.view.listening());
    s.view.listenButton().release();
    CHECK_FALSE(s.view.listening());
    CHECK_FALSE(s.bypassed());
    CHECK_FALSE(s.listened());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: la franja lleva el nombre completo en la pestana activa y el estado",
                 "[ws079][widget][identity]")
{
    Screen s(nullptr, 3);
    CHECK_FALSE(s.view.stripBounds().isEmpty());
    CHECK(s.view.listenButton().isVisible());
    const int current = s.view.tabsBar().currentTabIndex();
    REQUIRE(current >= 0);
    const auto* tab = s.view.tabsBar().tab(current);
    REQUIRE(tab != nullptr);
    CHECK(tab->isCurrent());
    // WS-113: el nombre completo y el formato van al titulo de la pestana activa (ya no hay franja de identidad)
    CHECK(tab->text().contains(juce::String::fromUTF8(s.view.state().label.c_str())));
    CHECK(tab->text().contains(juce::String::fromUTF8(s.view.state().format.c_str())));
    CHECK_FALSE(tab->bypassDot());

    s.view.toggleBypass();
    // WS-139: sin chip en la fila, el estado se percibe en el boton (encendido) y en su titulo accesible
    CHECK(s.view.bypassChip().getBounds().isEmpty());
    CHECK(s.view.bypassToggle().isToggled());
    CHECK(s.view.bypassToggle().getTitle() == "Bypass: activo");
    CHECK(s.view.tabsBar().tab(current)->bypassDot()); // el punto de bypass en la pestana
    // El cuerpo (y con el la ventana del editor) queda bajo la franja de pestanas
    CHECK(s.view.bodyBounds().getY() >= s.view.stripBounds().getBottom());
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: los controles nuevos cumplen el objetivo tactil", "[ws079][widget][touch]")
{
    LibraryPrefs prefs;
    for (const auto d : {Density::Normal, Density::Touch})
    {
        Screen s(&prefs, 3, d);
        s.view.setSearch("a"); // hace visible el boton de borrar
        REQUIRE(s.view.switchAb(AbSlot::B));
        const int target = minTouchTarget(d);
        INFO(densityName(d));
        for (auto* c : std::initializer_list<juce::Component*>{&s.view.abButton(AbSlot::A), &s.view.abButton(AbSlot::B),
                                                               &s.view.copyAbButton(), &s.view.clearSearchButton(),
                                                               &s.view.listenButton(), &s.view.searchEditor()})
        {
            CHECK(c->isVisible());
            CHECK(c->getHeight() >= target);
            CHECK(c->getWidth() >= target);
        }
        s.view.setSearch({});
        CHECK(s.view.openAllButton().getHeight() >= target);
        for (int i = 0; i < s.view.paramList().sectionCount(); ++i)
            if (!s.view.paramList().sectionIsKey(i))
                CHECK(s.view.paramList().sectionHeader(i)->getHeight() >= target);
        for (int i = 0; i < s.view.paramList().controlCount(); ++i)
        {
            const auto* c = s.view.paramList().control(i);
            CHECK(c->getHeight() >= target);
            CHECK(c->sliderBounds().getHeight() >= target);
            CHECK(c->valueBounds().getWidth() >= target);
        }
    }
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: auditoria de solapes a tres tamanos de texto y dos densidades",
                 "[ws079][widget][audit]")
{
    ScaleGuard guard;
    LibraryPrefs prefs;
    for (const auto scale : {TextScale::Normal, TextScale::Large, TextScale::XLarge})
        for (const auto d : {Density::Normal, Density::Touch})
            for (const std::uint32_t plugin : {1u, 2u, 3u})
                for (const int width : {1024, 1280})
                {
                    setCurrentTextScale(scale);
                    Screen s(&prefs, plugin, d, width);
                    s.view.paramList().setAllOpen(true);
                    REQUIRE(s.view.switchAb(AbSlot::B)); // enseña el chip de A/B
                    s.view.toggleBypass();               // chip «En bypass»
                    INFO("escala " << static_cast<int>(scale) << ", " << densityName(d) << ", plugin " << plugin
                                   << ", ancho " << width);
                    const auto screen = s.view.getLocalBounds();

                    // 1) Hermanos directos de la pantalla: disjuntos y dentro de ella
                    std::vector<juce::Component*> kids;
                    for (auto* c : s.view.getChildren())
                        if (c->isVisible() && !c->getBounds().isEmpty())
                            kids.push_back(c);
                    for (std::size_t a = 0; a < kids.size(); ++a)
                    {
                        CHECK(screen.contains(kids[a]->getBounds()));
                        for (std::size_t b = a + 1; b < kids.size(); ++b)
                        {
                            INFO(kids[a]->getTitle().toRawUTF8() << " / " << kids[b]->getTitle().toRawUTF8());
                            CHECK(disjoint(kids[a]->getBounds(), kids[b]->getBounds()));
                        }
                    }
                    // 2) Las pestanas no pisan a los chips ni al boton de la franja
                    for (auto* c : {static_cast<juce::Component*>(&s.view.listenButton()),
                                    static_cast<juce::Component*>(&s.view.bypassChip()),
                                    static_cast<juce::Component*>(&s.view.showChip()),
                                    static_cast<juce::Component*>(&s.view.noEditorChip())})
                        if (c->isVisible() && !c->getBounds().isEmpty())
                        {
                            CHECK(s.view.headerBounds().contains(c->getBounds())); // WS-139: la fila unica
                            CHECK(disjoint(s.view.tabsBar().getBounds(), c->getBounds()));
                        }
                    // 3) El texto propio cabe (botones, chips)
                    CHECK(s.view.listenButton().contentFits());
                    for (auto* b : {&s.view.abButton(AbSlot::A), &s.view.abButton(AbSlot::B)})
                        if (b->isVisible()) // WS-139: con poco ancho A/B pasan al menu «…»
                            CHECK(b->contentFits());
                    for (auto* b : {&s.view.copyAbButton(), &s.view.openAllButton()})
                        if (b->isVisible())
                            CHECK(b->contentFits());
                    if (s.view.abChip().isVisible())
                        CHECK(s.view.abChip().contentFits());

                    // 4) Dentro de la lista: controles y cabeceras visibles disjuntos y dentro del ancho
                    auto& list = s.view.paramList();
                    std::vector<juce::Rectangle<int>> boxes;
                    for (int i = 0; i < list.sectionCount(); ++i)
                        if (auto* h = list.sectionHeader(i); h != nullptr && h->isVisible())
                            boxes.push_back(h->getBounds());
                    for (int i = 0; i < list.controlCount(); ++i)
                    {
                        auto* c = list.control(i);
                        if (!c->isVisible())
                            continue;
                        boxes.push_back(c->getBounds());
                        const auto parts = c->partBounds();
                        for (std::size_t a = 0; a < parts.size(); ++a)
                        {
                            CHECK(c->getLocalBounds().contains(parts[a]));
                            for (std::size_t b = a + 1; b < parts.size(); ++b)
                                CHECK(disjoint(parts[a], parts[b]));
                        }
                    }
                    for (std::size_t a = 0; a < boxes.size(); ++a)
                    {
                        CHECK(boxes[a].getX() >= 0);
                        CHECK(boxes[a].getRight() <= list.getWidth());
                        for (std::size_t b = a + 1; b < boxes.size(); ++b)
                            CHECK(disjoint(boxes[a], boxes[b]));
                    }
                }
}

TEST_CASE_METHOD(JuceFixture, "ws079 widget: tema claro y densidad tactil recolocan sin perder controles",
                 "[ws079][widget][style]")
{
    LibraryPrefs prefs;
    Screen s(&prefs, 3, Density::Touch, 1280, ThemeMode::Light);
    const int count = s.view.paramList().controlCount();
    CHECK(count == 9);
    CHECK(s.view.paramList().control(0)->getHeight() ==
          ParamControl::cardHeight(layoutFor(Density::Touch, TextScale::Normal)));
    s.view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    CHECK(s.view.paramList().controlCount() == count);
    CHECK(s.view.paramList().control(0)->getHeight() ==
          ParamControl::cardHeight(layoutFor(Density::Normal, TextScale::Normal)));
    CHECK(s.view.paramList().sectionIsKey(0));
}
