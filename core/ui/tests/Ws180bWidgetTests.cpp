// WS-180 (b): módulo de plugin de la dirección A «Consola» con widgets JUCE SIN ventana (nada en el escritorio) sobre
// MockEngine. Ninguna prueba abre un editor real, una ventana de escritorio ni simula entrada del sistema: los toques
// llaman a los mismos manejadores que un toque real. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

struct Rig
{
    Rig(Density d, int width, int height, ThemeMode mode = ThemeMode::Dark)
    {
        std::string error;
        const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(),
                                             engine, error);
        INFO(error);
        REQUIRE(ok);
        RackViewOptions options;
        options.density = d;
        options.theme = mode;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setPluginLibrary(engine.get());
        rack->setSize(width, height);
        rack->setVisible(true);
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

juce::MouseEvent mouseAt(juce::Component& c, juce::Point<int> pos, bool down = true, bool right = false)
{
    const auto now = juce::Time::getCurrentTime();
    const auto mods = right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier;
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                            down ? mods : juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now,
                            pos.toFloat(), now, 1, false);
}

void tap(PluginCard& card, juce::Point<int> pos)
{
    card.mouseDown(mouseAt(card, pos));
    card.mouseUp(mouseAt(card, pos, false));
}

PluginCardModel modelOf(const char* name, CardState state, PluginFamily family = PluginFamily::EqFilter)
{
    PluginCardModel m;
    m.name = name;
    m.format = "VST3";
    m.vendor = "Acme";
    m.latencyMs = 0.6;
    m.state = state;
    m.family = family;
    m.eye = EyeStatus::Closed;
    return m;
}

struct Cell
{
    Density density;
    int width;
};

juce::Image render(PluginCard& card)
{
    juce::Image img(juce::Image::ARGB, std::max(1, card.getWidth()), std::max(1, card.getHeight()), true,
                    juce::SoftwareImageType());
    juce::Graphics g(img);
    card.paintEntireComponent(g, true);
    return img;
}

int countPixels(const juce::Image& img, bool (*match)(juce::Colour))
{
    int n = 0;
    for (int y = 0; y < img.getHeight(); ++y)
        for (int x = 0; x < img.getWidth(); ++x)
            n += match(img.getPixelAt(x, y)) ? 1 : 0;
    return n;
}

bool isAmber(juce::Colour c)
{
    return c.getRed() > 200 && c.getGreen() > 110 && c.getGreen() < 200 && c.getBlue() < 90;
}

bool isGreen(juce::Colour c)
{
    return c.getGreen() > 190 && c.getRed() < 170 && c.getBlue() < 180;
}

bool isRed(juce::Colour c)
{
    return c.getRed() > 200 && c.getGreen() < 120 && c.getBlue() < 110;
}

const std::vector<Density> kDensities = {Density::Normal, Density::Touch};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws180b rack: every visible module has bypass and eye as full touch targets at 1366 and 1920",
                 "[ws180][ws180b][widget][rack]")
{
    for (const auto d : kDensities)
        for (const auto size : {juce::Point<int>(1366, 768), juce::Point<int>(1920, 1080)})
        {
            Rig r(d, size.x, size.y);
            r.rack->showMode(Mode::Rack);
            int cards = 0;
            for (int i = 0; i < r.rack->columnCount(); ++i)
                for (const auto& slot : r.rack->column(i)->view().slots)
                {
                    auto* card = r.rack->column(i)->cards().cardFor(slot.id);
                    REQUIRE(card != nullptr);
                    if (!card->isVisible())
                        continue;
                    ++cards;
                    const auto l = card->layout();
                    const int ctl = card->metrics().ctl;
                    INFO("densidad " << (d == Density::Touch ? "tactil" : "normal") << " " << size.x << "x" << size.y
                                     << " ancho de tarjeta " << card->getWidth() << " plugin " << slot.id.value
                                     << " abre pantalla " << card->nameOpensScreen() << " forma "
                                     << static_cast<int>(card->form()) << " estado "
                                     << static_cast<int>(card->model().state));
                    // Bypass e identidad siempre son objetivos completos y no se solapan con el nombre ni entre sí
                    CHECK(l.bypass.getWidth() >= ctl);
                    CHECK(l.bypass.getHeight() >= ctl);
                    // La identidad es obligatoria salvo cuando el toque en el nombre ya abre la pantalla (ronda 3)
                    if (!card->nameOpensScreen())
                    {
                        CHECK(l.identity.getWidth() >= ctl);
                        CHECK(l.identity.getHeight() >= ctl);
                    }
                    CHECK_FALSE(l.identity.intersects(l.name));
                    CHECK_FALSE(l.identity.intersects(l.bypass));
                    CHECK_FALSE(l.bypass.intersects(l.name));
                    CHECK(card->getLocalBounds().contains(l.identity));
                    // El ojo cabe en los cuatro tamaños (ronda 3: en Táctil a 1366 la identidad es redundante porque el
                    // toque en el nombre abre la pantalla, y cede su sitio al ojo) y es un objetivo completo.
                    // (Excepción: una tira con un solo plugin en Táctil a 1366 sí admite el mini-panel; entonces la
                    // identidad es obligatoria y el ojo no cabe en 202 px.)
                    if (card->nameOpensScreen() || d == Density::Normal || card->getWidth() >= 240)
                        CHECK(l.eyeVisible);
                    CHECK(card->eyeButton().isVisible() == l.eyeVisible);
                    if (l.eyeVisible)
                    {
                        CHECK(l.eye.getWidth() >= ctl);
                        CHECK(l.eye.getHeight() >= ctl);
                        CHECK_FALSE(l.eye.intersects(l.bypass));
                        CHECK_FALSE(l.eye.intersects(l.name));
                        CHECK_FALSE(l.eye.intersects(l.identity));
                        CHECK(card->getLocalBounds().contains(l.eye));
                        CHECK(card->eyeButton().getBounds() == l.eye);
                    }
                    CHECK((l.name.getWidth() >= eyeTextMin(card->metrics().textMin) + 16 ||
                           !l.eyeVisible)); // con ojo, el nombre conserva su mínimo
                    // Sin celda «S» ni botón «...»: sólo los dos botones de las celdas laterales.
                    CHECK_FALSE(l.soloVisible);
                    CHECK(card->getNumChildComponents() == 2);
                }
            CHECK(cards >= 3);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180b rack: three modules fit in a strip at 1366x768 in Normal and two in Touch",
                 "[ws180][ws180b][widget][rack]")
{
    for (const auto d : kDensities)
    {
        Rig r(d, 1366, 768);
        r.rack->showMode(Mode::Rack);
        REQUIRE(r.rack->columnCount() >= 1);
        auto& column = *r.rack->column(0);
        const auto& m = column.metrics();
        const int zone = column.cards().stripLayout().cardZone;
        INFO("densidad " << (d == Density::Touch ? "tactil" : "normal") << " zona " << zone << " modulo "
                         << m.cardFull);
        // WS-205: el pie con la ruta resta un módulo en Táctil (módulo de 76 px): 3 en Normal, 2 en Táctil.
        const int expected = d == Density::Touch ? 2 : 3;
        CHECK(cardCapacity(m, zone, CardForm::Full) >= expected);
        // Y un canal con esos plugins los enseña todos, en forma llena (con el pie de la ruta reservado).
        std::vector<StripItem> items(static_cast<std::size_t>(expected));
        StripLayoutInput in;
        in.clientHeight = 768;
        in.cardWidth = column.getWidth() - 2 * m.stripPad;
        in.items = items;
        in.reserve = stripFooterHeight(m, 1);
        const auto layout = layoutStrip(m, in);
        CHECK(layout.form == CardForm::Full);
        CHECK(static_cast<int>(layout.visible.size()) == expected);
        CHECK(layout.hidden == 0);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: the eye shows once the name keeps its minimum next to the identity column",
                 "[ws180][ws180b][widget][layout]")
{
    // Anchos de tarjeta de un Rack de 5 tiras + salida a 1366 px: Normal 219 (cabe), Táctil 202 (ya no cabe: hacen
    // falta 240).
    struct Expect
    {
        Density density;
        int width;
        bool eye;
    };
    for (const auto& c : {Expect{Density::Normal, 219, true}, Expect{Density::Normal, 190, false},
                          Expect{Density::Touch, 202, false}, Expect{Density::Touch, 262, true}})
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, c.density, TextScale::Normal);
        card.setModel(modelOf("Compresor bajo", CardState::Active, PluginFamily::Dynamics));
        card.setSize(c.width, card.metrics().cardFull);
        const auto l = card.layout();
        INFO("ancho " << c.width << (c.density == Density::Touch ? " tactil" : " normal"));
        CHECK(l.eyeVisible == c.eye);
        CHECK(l.identity.getWidth() == card.metrics().ctl); // la identidad siempre
        CHECK(l.text.getWidth() > 0);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: priority name, bypass, identity, eye while the width shrinks; the identity never goes",
                 "[ws180][ws180b][widget][layout]")
{
    for (const auto d : kDensities)
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        card.setModel(modelOf("Pro-Q 4", CardState::Active));
        const auto& m = card.metrics();
        bool eyeGone = false;
        for (int width = 420; width >= 3 * m.ctl; width -= 2)
        {
            card.setSize(width, m.cardFull);
            const auto l = card.layout();
            INFO("ancho " << width);
            CHECK(l.bypass.getWidth() >= m.ctl);
            CHECK(l.identity.getWidth() == m.ctl);
            CHECK_FALSE(l.sketch.isEmpty());
            CHECK(l.identity.contains(l.sketch));
            CHECK_FALSE(l.identity.intersects(l.name));
            CHECK(l.name.getRight() == l.identity.getX());
            if (l.eyeVisible)
            {
                CHECK_FALSE(eyeGone);
                CHECK(l.text.getWidth() >= eyeTextMin(m.textMin));
                CHECK(l.eye.getRight() == width);
                CHECK(l.eye.getX() == l.identity.getRight());
            }
            else
                eyeGone = true;
        }
        CHECK(eyeGone);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: each state shows its own bypass cell and the right tint",
                 "[ws180][ws180b][widget][states]")
{
    struct Case
    {
        const char* what;
        CardState state;
        const char* label;
        bool enabled;
    };
    const Case cases[] = {{"activo", CardState::Active, "ON", true},
                          {"bypass", CardState::Bypass, "BYP", true},
                          {"cargando", CardState::Loading, "CARGA", false},
                          {"fallido", CardState::Failed, "FALLO", false},
                          {"salida silenciada", CardState::Sanitized, "ON", true},
                          {"inactivo", CardState::Inactive, "L\xc3\x8dM.", false}};
    for (const auto d : kDensities)
        for (const auto& c : cases)
        {
            PluginCard card;
            card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            card.setModel(modelOf("EQ voz", c.state));
            card.setSize(230, card.metrics().cardFull);
            INFO(c.what);
            const auto l = card.layout();
            CHECK(l.bypass.getWidth() >= card.metrics().ctl);
            auto& bypass = static_cast<ModuleBypassCell&>(*card.getChildComponent(0));
            CHECK(std::string(bypass.look().label) == c.label);
            CHECK(bypass.isEnabled() == c.enabled);
            CHECK(bypass.isToggled() == (c.state == CardState::Bypass));
            CHECK(help::idOf(bypass) == "rack.card-bypass");
            // Se pinta sin fallos en los dos temas
            for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
            {
                card.setStyle(mode, d, TextScale::Normal);
                card.setSize(230, card.metrics().cardFull);
                const auto img = render(card);
                CHECK(img.getWidth() == 230);
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: bypass paints amber stripes, struck name, hollow LED and BYP; active paints none of it",
                 "[ws180][ws180b][widget][states]")
{
    for (const auto d : kDensities)
    {
        PluginCard active;
        PluginCard bypass;
        for (auto* c : {&active, &bypass})
            c->setStyle(ThemeMode::Dark, d, TextScale::Normal);
        active.setModel(modelOf("EQ voz", CardState::Active));
        bypass.setModel(modelOf("EQ voz", CardState::Bypass));
        for (auto* c : {&active, &bypass})
            c->setSize(230, c->metrics().cardFull);
        const auto a = render(active);
        const auto b = render(bypass);
        INFO("densidad " << (d == Density::Touch ? "tactil" : "normal"));
        CHECK(countPixels(a, isAmber) == 0);
        CHECK(countPixels(b, isAmber) > 150); // borde, nombre tachado, aro del LED y «BYP»
        CHECK(countPixels(a, isGreen) > 30);  // LED lleno y dibujo en verde
        // El rayado cambia el fondo respecto al activo: hay muchos píxeles distintos.
        int differing = 0;
        for (int y = 0; y < a.getHeight(); ++y)
            for (int x = 0; x < a.getWidth(); ++x)
                differing += a.getPixelAt(x, y) != b.getPixelAt(x, y) ? 1 : 0;
        CHECK(differing > 1500);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: the eye shows amber when open, red over PANIC, dimmed without editor",
                 "[ws180][ws180b][widget][states]")
{
    struct Case
    {
        EyeStatus eye;
        ModuleEyeInk ink;
        bool enabled;
    };
    const Case cases[] = {
        {EyeStatus::Closed, ModuleEyeInk::Normal, true},  {EyeStatus::Open, ModuleEyeInk::Open, true},
        {EyeStatus::NoEditor, ModuleEyeInk::Dim, false},  {EyeStatus::Unavailable, ModuleEyeInk::Dim, false},
        {EyeStatus::PanicOver, ModuleEyeInk::Over, true}, {EyeStatus::PanicHidden, ModuleEyeInk::Hidden, true}};
    for (const auto d : kDensities)
        for (const auto& c : cases)
        {
            PluginCard card;
            card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
            auto model = modelOf("EQ voz", CardState::Active);
            model.eye = c.eye;
            card.setModel(model);
            card.setSize(300, card.metrics().cardFull);
            INFO("ojo " << static_cast<int>(c.eye));
            REQUIRE(card.layout().eyeVisible);
            auto& eye = static_cast<ModuleEyeCell&>(card.eyeButton());
            CHECK(eye.ink() == c.ink);
            CHECK(eye.isEnabled() == c.enabled);
            const auto img = render(card);
            const auto inEye = img.getClippedImage(card.layout().eye);
            if (c.ink == ModuleEyeInk::Open)
                CHECK(countPixels(inEye, isAmber) > inEye.getWidth() * inEye.getHeight() / 2);
            if (c.ink == ModuleEyeInk::Over || c.ink == ModuleEyeInk::Hidden)
                CHECK(countPixels(inEye, isRed) > inEye.getWidth() * inEye.getHeight() / 2);
            if (c.ink == ModuleEyeInk::Normal || c.ink == ModuleEyeInk::Dim)
            {
                CHECK(countPixels(inEye, isAmber) == 0);
                CHECK(countPixels(inEye, isRed) == 0);
            }
        }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: a window open with the eye hidden is still flagged next to the name (Touch)",
                 "[ws180][ws180b][widget][states]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Touch, TextScale::Normal);
    auto model = modelOf("Pro-Q 4", CardState::Active);
    model.floating = true;
    model.eye = EyeStatus::Open;
    card.setModel(model);
    card.setSize(150, card.metrics().cardFull); // tan estrecha que el ojo no cabe
    CHECK_FALSE(card.layout().eyeVisible);
    CHECK(card.getTitle().contains("flotante"));
    const auto img = render(card);
    CHECK(countPixels(img, isAmber) > 20); // el indicador `openExternal` en ámbar
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: every sketch family paints in both themes and densities, with and without bypass",
                 "[ws180][ws180b][widget][sketch]")
{
    const PluginFamily families[] = {PluginFamily::EqFilter, PluginFamily::Dynamics, PluginFamily::Reverb,
                                     PluginFamily::DelayMod, PluginFamily::Other};
    const char* names[] = {"EQ", "Compresor", "Gate", "De-esser", "Reverb", "Delay", "Cosa rara"};
    for (const auto d : kDensities)
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
            for (const auto family : families)
                for (const auto* name : names)
                    for (const auto state : {CardState::Active, CardState::Bypass})
                    {
                        PluginCard card;
                        card.setStyle(mode, d, TextScale::Normal);
                        card.setModel(modelOf(name, state, family));
                        card.setSize(260, card.metrics().cardFull);
                        const auto l = card.layout();
                        INFO(name << " familia " << static_cast<int>(family));
                        CHECK_FALSE(l.sketch.isEmpty());
                        CHECK(l.sketch.getHeight() == 20);
                        CHECK(render(card).getWidth() == 260);
                    }
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: the drawings differ from one family to another",
                 "[ws180][ws180b][widget][sketch]")
{
    // Compara el recuadro de la miniatura de EQ, compresor, gate, de-esser, reverb y delay: seis dibujos distintos y la
    // placa con iniciales de «Otros» distinta de todos.
    struct Entry
    {
        const char* name;
        PluginFamily family;
    };
    const Entry entries[] = {{"Pro-Q 4", PluginFamily::EqFilter}, {"Comp", PluginFamily::Dynamics},
                             {"Gate", PluginFamily::Dynamics},    {"De-esser", PluginFamily::Dynamics},
                             {"Reverb", PluginFamily::Reverb},    {"Echo", PluginFamily::DelayMod},
                             {"Cosa rara", PluginFamily::Other}};
    std::vector<juce::Image> shots;
    for (const auto& e : entries)
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
        card.setModel(modelOf(e.name, CardState::Active, e.family));
        card.setSize(260, card.metrics().cardFull);
        const auto l = card.layout();
        REQUIRE_FALSE(l.sketch.isEmpty());
        shots.push_back(render(card).getClippedImage(l.sketch).createCopy());
    }
    for (std::size_t i = 0; i < shots.size(); ++i)
        for (std::size_t j = i + 1; j < shots.size(); ++j)
        {
            int differing = 0;
            for (int y = 0; y < shots[i].getHeight(); ++y)
                for (int x = 0; x < shots[i].getWidth(); ++x)
                    differing += shots[i].getPixelAt(x, y) != shots[j].getPixelAt(x, y) ? 1 : 0;
            INFO(entries[i].name << " contra " << entries[j].name);
            CHECK(differing > 40);
        }
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: gestures keep working without the menu button",
                 "[ws180][ws180b][widget][gestures]")
{
    for (const auto d : kDensities)
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        card.setModel(modelOf("Pro-Q 4", CardState::Active));
        card.setSize(260, card.metrics().cardFull);
        int activate = 0, screen = 0, menu = 0, bypass = 0, eye = 0;
        bool lastBypass = false;
        card.onActivate = [&] { ++activate; };
        card.onOpenScreen = [&] { ++screen; };
        card.onMenu = [&] { ++menu; };
        card.onBypass = [&](bool b)
        {
            ++bypass;
            lastBypass = b;
        };
        card.onEye = [&] { ++eye; };
        const auto l = card.layout();
        REQUIRE_FALSE(l.sketch.isEmpty());

        // Un toque en CUALQUIER punto del nombre (todo su ancho, arriba y abajo) despliega el mini-panel
        int taps = 0;
        for (const int x : {l.name.getX() + 2, l.text.getX() + 6, l.text.getCentre().x, l.name.getRight() - 2})
            for (const int y : {3, 14, card.getHeight() / 2, card.getHeight() - 14, card.getHeight() - 3})
            {
                tap(card, {x, y});
                ++taps;
            }
        CHECK(activate == taps);
        CHECK(screen == 0);
        // Un toque en cualquier punto de la columna de identidad abre la pantalla del plugin
        int screens = 0;
        for (const int x : {l.identity.getX() + 1, l.identity.getCentre().x, l.identity.getRight() - 1})
            for (const int y : {1, card.getHeight() / 2, card.getHeight() - 2})
            {
                tap(card, {x, y});
                ++screens;
            }
        CHECK(screen == screens);
        CHECK(activate == taps);
        // Las dos zonas no se solapan y la de identidad es un objetivo táctil completo
        CHECK_FALSE(l.identity.intersects(l.name));
        CHECK(l.identity.getWidth() >= card.metrics().ctl);
        CHECK(l.identity.getHeight() >= card.metrics().ctl);
        screen = 0;

        card.mouseDoubleClick(mouseAt(card, l.text.getCentre()));
        CHECK(screen == 1);

        // Clic derecho: menú
        card.mouseDown(mouseAt(card, l.text.getCentre(), true, true));
        CHECK(menu == 1);
        // Mayús+F10: menú
        CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::F10Key, juce::ModifierKeys::shiftModifier, 0)));
        CHECK(menu == 2);

        // La celda de bypass y el ojo son los botones de siempre
        card.getChildComponent(0)->setVisible(true);
        static_cast<IconButton&>(*card.getChildComponent(0)).onClick();
        CHECK(bypass == 1);
        CHECK(lastBypass); // activo -> pide bypass
        card.eyeButton().onClick();
        CHECK(eye == 1);
        // Mover con teclado sigue
        MoveDir seen = MoveDir::Up;
        bool moved = false;
        card.onKeyMove = [&](MoveDir dir)
        {
            seen = dir;
            moved = true;
        };
        CHECK(card.keyPressed(juce::KeyPress(juce::KeyPress::downKey, juce::ModifierKeys::commandModifier, 0)));
        CHECK(moved);
        CHECK(seen == MoveDir::Down);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: a failed plugin keeps the identity column (plate) and the name still activates",
                 "[ws180][ws180b][widget][gestures]")
{
    PluginCard card;
    card.setStyle(ThemeMode::Dark, Density::Touch, TextScale::Normal);
    card.setModel(modelOf("Pro-Q 4", CardState::Failed));
    card.setSize(220, card.metrics().cardFull);
    int activate = 0, screen = 0;
    card.onActivate = [&] { ++activate; };
    card.onOpenScreen = [&] { ++screen; };
    const auto l = card.layout();
    CHECK_FALSE(l.sketch.isEmpty()); // placa de iniciales, atenuada
    tap(card, l.text.getCentre());
    CHECK(activate == 1);
    CHECK(screen == 0);
    tap(card, l.identity.getCentre());
    CHECK(screen == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws180b card: compact form keeps the four cells in ctl height; name toggles, identity opens",
                 "[ws180][ws180b][widget][layout]")
{
    for (const auto d : kDensities)
    {
        // 5 plugins por tira a 1366 en Normal, 4 en Táctil, pasan a la forma compacta
        const auto m = layoutFor(d, TextScale::Normal);
        std::vector<StripItem> items(d == Density::Normal ? 5 : 4);
        StripLayoutInput in;
        in.clientHeight = 768;
        in.cardWidth = d == Density::Normal ? 219 : 202;
        in.items = items;
        INFO("densidad " << (d == Density::Normal ? "normal" : "tactil"));
        CHECK(layoutStrip(m, in).form == CardForm::Compact);

        PluginCard card;
        card.setStyle(ThemeMode::Dark, d, TextScale::Normal);
        card.setForm(CardForm::Compact);
        card.setModel(modelOf("Pro-Q 4", CardState::Active));
        card.setSize(in.cardWidth, card.metrics().cardCompact);
        const auto l = card.layout();
        CHECK(card.preferredHeight() == card.metrics().ctl);
        CHECK(l.meta.empty());           // sin segunda línea
        CHECK_FALSE(l.sketch.isEmpty()); // pero la identidad sigue
        CHECK(l.identity.getWidth() >= card.metrics().ctl);
        CHECK(l.identity.getHeight() >= card.metrics().ctl);
        CHECK(l.bypass.getHeight() == card.metrics().ctl);
        CHECK_FALSE(l.identity.intersects(l.name));
        CHECK(render(card).getHeight() == card.metrics().ctl);
        int activate = 0, screen = 0;
        card.onActivate = [&] { ++activate; };
        card.onOpenScreen = [&] { ++screen; };
        for (const int x : {l.name.getX() + 2, l.text.getCentre().x, l.name.getRight() - 2})
            tap(card, {x, card.getHeight() / 2});
        CHECK(activate == 3);
        CHECK(screen == 0);
        for (const int x : {l.identity.getX() + 1, l.identity.getCentre().x, l.identity.getRight() - 1})
            tap(card, {x, card.getHeight() / 2});
        CHECK(screen == 3);
        CHECK(activate == 3);
    }
}

TEST_CASE_METHOD(JuceFixture, "ws180b rack: bypass from the module cell still reaches the engine",
                 "[ws180][ws180b][widget][rack]")
{
    Rig r(Density::Normal, 1366, 768);
    r.rack->showMode(Mode::Rack);
    PluginCardView* card = nullptr;
    PluginId id;
    for (int i = 0; i < r.rack->columnCount() && card == nullptr; ++i)
        for (const auto& slot : r.rack->column(i)->view().slots)
            if (auto* c = r.rack->column(i)->cards().cardFor(slot.id); c != nullptr && c->isVisible())
            {
                card = c;
                id = slot.id;
                break;
            }
    REQUIRE(card != nullptr);
    const bool before = card->model().state == CardState::Bypass;
    static_cast<IconButton&>(*card->getChildComponent(0)).onClick();
    bool after = false;
    for (const auto& c : r.engine->state().channels)
        for (const auto& s : c.slots)
            if (s.id == id)
                after = s.bypass;
    CHECK(after == !before);
}

TEST_CASE_METHOD(JuceFixture, "ws180b card: the activity bar at the foot of the name cell paints only with data",
                 "[ws180][ws180b][widget][states]")
{
    for (const auto d : kDensities)
    {
        PluginCard quiet;
        PluginCard loud;
        PluginCard clipping;
        for (auto* c : {&quiet, &loud, &clipping})
            c->setStyle(ThemeMode::Dark, d, TextScale::Normal);
        auto model = modelOf("EQ voz", CardState::Active);
        quiet.setModel(model); // sin dato (kMinDb): nada
        model.activityDb = -12.0f;
        loud.setModel(model);
        model.activityDb = 0.0f;
        model.clipping = true;
        clipping.setModel(model);
        for (auto* c : {&quiet, &loud, &clipping})
            c->setSize(260, c->metrics().cardFull);
        const auto foot = [](PluginCard& c)
        { return render(c).getClippedImage({1, c.getHeight() - 3, c.getWidth() - 2, 2}); };
        CHECK(countPixels(foot(quiet), isGreen) == 0);
        CHECK(countPixels(foot(quiet), isRed) == 0);
        CHECK(countPixels(foot(loud), isGreen) > 20);
        CHECK(countPixels(foot(clipping), isRed) > 100);
    }
}
