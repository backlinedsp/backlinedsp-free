// WS-205: el pie de cada tira del Rack («→ Sal 1-2», «↗ Reverb −12 · Delay −∞») y «Va a», sobre el Rack completo con
// MockEngine (widgets JUCE sin ventana: nada en el escritorio, ninguna entrada simulada, ningún dispositivo). Cubre que
// cada tira activa lo enseña (también con muchas tarjetas y con la ventana baja), que los textos caben con la fuente
// real en Normal y Táctil, que tocar la ruta abre «Va a» y elegir «Sal 2» manda UNA orden sin aviso, SHOW, los envíos
// que abren la Cadena y la ayuda enlazada. Nombres de TEST_CASE sólo ASCII.

#include "AlertsProbe.h"
#include "ChainTestSupport.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace chain_test;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

const std::string kMinus = "\xE2\x88\x92";
const std::string kInf = "\xE2\x88\x9E";
const std::string kDot = "\xC2\xB7";
const std::string kArrow = "\xE2\x86\x92";
const std::string kNorth = "\xE2\x86\x97";
const std::string kDots = "\xE2\x80\xA6";

/// Cinco tiras (una fila en Normal 1366x768): 1 «Voz» sale por la 3 (el dispositivo sólo tiene 2), 2 «Bajo DI» sale por
/// 1-2 con envíos a «Reverb» (−12) y «Delay» (cerrado), 3 «Muchos» lleva ocho plugins (no caben todas las tarjetas), 4
/// «Reverb» y 5 «Delay» son buses.
SessionModel routeSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    auto voz = makeChannel(1, "Voz", 1, 0);
    voz.out = {3};
    voz.chain = {PluginId{1}};
    auto bajo = makeChannel(2, "Bajo DI", 2, 0);
    bajo.out = {1, 2};
    bajo.chain = {PluginId{2}, PluginId{3}};
    auto muchos = makeChannel(3, "Muchos", 3, 0);
    muchos.out = {1, 2};
    for (std::uint32_t p = 10; p < 18; ++p)
        muchos.chain.push_back(PluginId{p});
    auto reverb = makeChannel(4, "Reverb", 0, 0);
    reverb.kind = ChannelKind::Bus;
    reverb.out = {1, 2};
    auto delay = makeChannel(5, "Delay", 0, 0);
    delay.kind = ChannelKind::Bus;
    delay.out = {1, 2};
    s.channels = {voz, bajo, muchos, reverb, delay};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp bajo"), makePlugin(3, "EQ bajo")};
    for (std::uint32_t p = 10; p < 18; ++p)
        s.plugins.push_back(makePlugin(p, ("Plugin " + std::to_string(p)).c_str()));
    s.nextId.ch = 6;
    s.nextId.pl = 18;
    return s;
}

/// Doce canales de directo y un bus (como la consola de WS-204): el Rack parte en varias filas y baja el alto de cada
/// una.
SessionModel crowdedSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    std::uint32_t id = 1;
    for (const char* name : {"Voz", "Bajo DI", "Bombo", "Caja", "Tom 1", "Tom 2", "Aereo L", "Aereo R", "Guitarra",
                             "Teclas", "Coros R", "Coros L"})
    {
        auto c = makeChannel(id, name, static_cast<int>(id), 0);
        c.out = {1, 2};
        s.channels.push_back(c);
        ++id;
    }
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    auto bus = makeChannel(13, "Bus FX", 0, 0);
    bus.kind = ChannelKind::Bus;
    bus.out = {1, 2};
    s.channels.push_back(bus);
    s.plugins = {makePlugin(3, "Comp bajo"), makePlugin(4, "EQ bajo")};
    s.nextId.ch = 14;
    s.nextId.pl = 5;
    return s;
}

struct Rig
{
    Rig(SessionModel session, Density d, EditionLimits limits = EditionLimits::unlimited(), bool withSends = true)
        : density(d)
    {
        engine = std::make_unique<MockEngine>(std::move(session), limits);
        engine->simulateDevicePorts(2, 2); // como el motor real con la Volt 2: la salida 3 no existe
        if (withSends)
        {
            REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(4)), false, -12.0f, false) == CommandResult::Ok);
            REQUIRE(engine->addSend(ch(2), SendTarget::toBus(ch(5)), false, kMinDb, false) == CommandResult::Ok);
        }
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        rack = std::make_unique<RackView>(*engine, options);
        rack->setSize(d == Density::Touch ? 1280 : 1366, d == Density::Touch ? 800 : 768);
    }

    explicit Rig(Density d = Density::Normal) : Rig(routeSession(), d)
    {
    }

    ChannelColumn* column(std::uint32_t channel) const
    {
        for (int i = 0; i < static_cast<int>(engine->state().channels.size()); ++i)
            if (engine->state().channels[static_cast<std::size_t>(i)].id == ch(channel))
                return rack->column(i);
        return nullptr;
    }
    const ChannelView& view(std::uint32_t channel) const
    {
        const ChannelView* found = nullptr;
        for (const auto& c : engine->state().channels)
            if (c.id == ch(channel))
                found = &c;
        REQUIRE(found != nullptr);
        return *found;
    }
    int notices() const
    {
        return alertsprobe::rackNotices(*rack).count();
    }

    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
};

int expectedTarget(Density d)
{
    return d == Density::Touch ? 56 : 44; // objetivos táctiles: 44 px en Normal y 56 en Táctil
}

std::string helpText(const char* id)
{
    const auto* entry = help::find(id);
    REQUIRE(entry != nullptr);
    return std::string(entry->text);
}

bool overlaps(const juce::Rectangle<int>& a, const juce::Rectangle<int>& b)
{
    return !a.isEmpty() && !b.isEmpty() && a.intersects(b);
}

/// Los rectángulos de las demás partes visibles de la columna (que el pie no puede pisar).
std::vector<std::pair<std::string, juce::Rectangle<int>>> otherParts(ChannelColumn& c, bool withSends)
{
    std::vector<std::pair<std::string, juce::Rectangle<int>>> parts;
    parts.emplace_back("tarjetas", c.cards().getBounds());
    if (c.addZone().isVisible())
        parts.emplace_back("anadir", c.addZone().getBounds());
    if (withSends && c.sendsRow().isVisible())
        parts.emplace_back("envios", c.sendsRow().getBounds());
    parts.emplace_back("medidor-in", c.inMeter().getBounds());
    parts.emplace_back("medidor-out", c.outMeter().getBounds());
    parts.emplace_back("fader", c.fader().getBounds());
    parts.emplace_back("mute", c.muteToggle().getBounds());
    parts.emplace_back("solo", c.soloToggle().getBounds());
    parts.emplace_back("bypass", c.bypassToggle().getBounds());
    return parts;
}
} // namespace

// ---- CA2: el pie está en cada tira activa ---------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws205 widget: every active strip shows the route and the sends, in Normal and Touch",
                 "[ws205][widget][rack][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density);
        REQUIRE(r.rack->grid().rows == 1); // una fila: el pie lleva ruta y envíos
        std::map<int, std::vector<int>> routeTops;
        int strips = 0;
        for (const auto& channel : r.engine->state().channels)
        {
            auto* c = r.column(channel.id.value);
            REQUIRE(c != nullptr);
            INFO("canal " << channel.name);
            CHECK(c->routeRow().isVisible());
            CHECK(c->routeRow().getHeight() >= expectedTarget(density));
            CHECK(c->routeRow().getWidth() >= expectedTarget(density));
            CHECK(c->routeRow().getY() >= 0);
            CHECK(c->routeRow().getBottom() <= c->getHeight());
            for (const auto& [name, bounds] : otherParts(*c, true))
            {
                INFO("pisa a " << name);
                CHECK_FALSE(overlaps(c->routeRow().getBounds(), bounds));
            }
            // Sólo «Bajo DI» manda a buses.
            const bool sends = channel.id == ch(2);
            CHECK(c->sendsRow().isVisible() == sends);
            if (sends)
            {
                CHECK(c->sendsRow().getHeight() >= expectedTarget(density));
                // Una sola fila: los envíos van a la derecha de la ruta, a la misma altura, sin solaparse y llenando la
                // fila hasta el borde interior de la tira.
                CHECK(c->sendsRow().getY() == c->routeRow().getY());
                CHECK(c->sendsRow().getHeight() == c->routeRow().getHeight());
                CHECK(c->sendsRow().getX() >= c->routeRow().getRight());
                CHECK(c->sendsRow().getRight() == c->getWidth() - layoutFor(density, TextScale::Normal).stripPad);
                CHECK(c->sendsRow().getWidth() >= expectedTarget(density));
                CHECK(c->routeRow().getWidth() >= expectedTarget(density));
                CHECK_FALSE(overlaps(c->sendsRow().getBounds(), c->routeRow().getBounds()));
                CHECK(c->sendsRow().contentFits());
                CHECK(c->routeRow().contentFits());
                for (const auto& [name, bounds] : otherParts(*c, false))
                {
                    INFO("los envios pisan a " << name);
                    CHECK_FALSE(overlaps(c->sendsRow().getBounds(), bounds));
                }
            }
            else
            {
                // Sin envíos la ruta ocupa toda la fila.
                CHECK(c->routeRow().getWidth() == c->getWidth() - 2 * layoutFor(density, TextScale::Normal).stripPad);
            }
            routeTops[c->getY()].push_back(c->getY() + c->routeRow().getY());
            ++strips;
        }
        REQUIRE(strips == 5);
        // El pie de todas las tiras de la fila queda a la misma altura, lleven envíos o no.
        REQUIRE(routeTops.size() == 1);
        for (const int top : routeTops.begin()->second)
            CHECK(top == routeTops.begin()->second.front());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: a strip with more plugins than fit still shows the route under the +N card",
                 "[ws205][widget][rack][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density);
        auto* many = r.column(3);
        REQUIRE(many != nullptr);
        REQUIRE(r.view(3).slots.size() == 8);
        REQUIRE(many->cards().stripLayout().hidden > 0); // el caso se montó: «+N más»
        CHECK(many->routeRow().isVisible());
        CHECK(many->routeRow().text().toStdString() == kArrow + " Sal 1-2");
        // Las tarjetas (y su «+N más») acaban antes de que empiece el pie.
        CHECK(many->cards().getBottom() <= many->routeRow().getY());
        CHECK(many->cards().stripLayout().usedHeight <= many->cards().stripLayout().cardZone);
        // El pie sale del presupuesto de las tarjetas, no del fader: la tira mide lo mismo que otra con pocos plugins.
        auto* few = r.column(1);
        REQUIRE(few != nullptr);
        CHECK(many->getHeight() == few->getHeight());
        CHECK(many->fader().getBottom() == few->fader().getBottom());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: with twelve channels and a low window every strip keeps the one-row footer with its "
                 "sends",
                 "[ws205][widget][rack][layout]")
{
    Rig r(crowdedSession(), Density::Normal, EditionLimits::unlimited(), false);
    // «Bajo DI» (ch2) manda a «Bus FX» (ch13).
    REQUIRE(r.engine->addSend(ch(2), SendTarget::toBus(ch(13)), false, -6.0f, false) == CommandResult::Ok);
    // WS-225: con doce canales y esta ventana habría barra de bancos; en una ventana estrecha (sin sitio para seis
    // tiras de 150 px) el Rack es la disposición de siempre, en varias filas.
    r.rack->setSize(1100, 768);
    REQUIRE(r.rack->grid().rows > 1);   // la consola de doce canales parte el Rack en varias filas
    CHECK(r.rack->scrollsVertically()); // y ni así caben a esta altura: se desplaza
    int strips = 0;
    for (const auto& channel : r.engine->state().channels)
    {
        auto* c = r.column(channel.id.value);
        REQUIRE(c != nullptr);
        INFO("canal " << channel.name);
        CHECK(c->routeRow().isVisible());
        CHECK(c->routeRow().getHeight() >= 44);
        CHECK(c->routeRow().getBottom() <= c->getHeight());
        for (const auto& [name, bounds] : otherParts(*c, true))
        {
            INFO("pisa a " << name);
            CHECK_FALSE(overlaps(c->routeRow().getBounds(), bounds));
        }
        // Una sola fila: los envíos ya no se omiten con la fila a su altura mínima.
        CHECK(c->sendsRow().isVisible() == (channel.id == ch(2)));
        CHECK(c->cards().stripLayout().usedHeight <= c->cards().stripLayout().cardZone);
        ++strips;
    }
    REQUIRE(strips == 13);
    CHECK(r.column(2)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    CHECK(busSendCount(r.view(2)) == 1);
    CHECK(r.column(2)->sendsRow().text().toStdString().rfind(kNorth + " ", 0) == 0);
    CHECK(r.column(2)->sendsRow().contentFits());
    // Todos los pies a la misma altura dentro de cada fila.
    std::map<int, int> footerTop;
    for (const auto& channel : r.engine->state().channels)
    {
        auto* c = r.column(channel.id.value);
        const auto [it, inserted] = footerTop.emplace(c->getY(), c->getY() + c->routeRow().getY());
        (void)inserted;
        CHECK(it->second == c->getY() + c->routeRow().getY());
    }
    CHECK(footerTop.size() > 1);
}

TEST_CASE_METHOD(JuceFixture, "ws205 widget: an empty rack and an inactive channel have no footer and do not throw",
                 "[ws205][widget][rack][layout]")
{
    SessionModel empty;
    empty.name = "Vacia";
    empty.audio.sampleRate = 48000.0;
    {
        Rig r(empty, Density::Normal, EditionLimits::unlimited(), false);
        CHECK(r.engine->state().channels.empty());
        CHECK(r.column(1) == nullptr);
        REQUIRE_NOTHROW(r.rack->setSize(1000, 600));
    }
    // Sólo los dos primeros canales están dentro de la edición: el tercero es inactivo y no ofrece «Va a».
    EditionLimits limits = EditionLimits::unlimited();
    limits.channels = 2;
    Rig r(routeSession(), Density::Normal, limits, false);
    REQUIRE(r.view(1).active);
    REQUIRE_FALSE(r.view(3).active);
    CHECK(r.column(1)->routeRow().isVisible());
    CHECK_FALSE(r.column(3)->routeRow().isVisible());
    CHECK_FALSE(r.column(3)->sendsRow().isVisible());
    r.rack->openRouteMenu(ch(3));
    CHECK_FALSE(r.rack->routeMenuOpen());
}

// ---- los textos caben con la fuente real ----------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws205 widget: the route and the sends fit the strip width in Normal and Touch",
                 "[ws205][widget][rack][text]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        Rig r(density);
        // «→ Sal 3 · no disponible» (Voz sale por la 3 y el dispositivo tiene 2, sin envíos), «→ Sal 1-2» y los envíos.
        auto& missing = r.column(1)->routeRow();
        auto& pair = r.column(2)->routeRow();
        auto& sends = r.column(2)->sendsRow();
        REQUIRE(sends.isVisible());
        const std::string missingText = missing.text().toStdString();
        const std::string pairText = pair.text().toStdString();
        const std::string sendsText = sends.text().toStdString();
        INFO("«" << missingText << "» «" << pairText << "» «" << sendsText << "» ruta " << pair.getWidth()
                 << " + envíos " << sends.getWidth() << " px");
        CHECK(missing.warn()); // una salida que no existe se pinta como error además de decirlo
        CHECK_FALSE(pair.warn());
        CHECK(missingText == kArrow + " Sal 3 " + kDot + " no disponible"); // sin envíos, la ruta entera
        CHECK(pairText == kArrow + " Sal 1-2");
        // Los envíos, con la ruta al lado, se resumen sin partir ninguna palabra: «+N» o «↗ N».
        const std::string whole = kNorth + " Reverb " + kMinus + "12 " + kDot + " Delay " + kMinus + kInf;
        CHECK(sendsText.rfind(kNorth + " ", 0) == 0);
        CHECK(sendsText.find(kDots) == std::string::npos);
        CHECK(sendsText != whole);
        CHECK(missing.contentFits());
        CHECK(pair.contentFits());
        CHECK(sends.contentFits());
        // La ayuda y el lector de pantalla dicen el texto entero aunque la celda lo haya resumido.
        CHECK(sends.getTitle().contains(juce::String::fromUTF8(whole.c_str())));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: a wide strip shows the sends whole and a narrow one folds them without overlapping",
                 "[ws205][widget][rack][text]")
{
    Rig r(Density::Normal);
    auto* c = r.column(2);
    REQUIRE(c != nullptr);
    const std::string whole = kNorth + " Reverb " + kMinus + "12 " + kDot + " Delay " + kMinus + kInf;
    c->setSize(420, c->getHeight());
    CHECK(c->sendsRow().text().toStdString() == whole);
    CHECK(c->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    CHECK(c->sendsRow().contentFits());
    for (const int width : {260, 220, 150, 120})
    {
        INFO("tira de " << width << " px");
        c->setSize(width, c->getHeight());
        const auto text = c->sendsRow().text().toStdString();
        INFO("envios: " << text << ", ruta: " << c->routeRow().text().toStdString());
        CHECK(c->sendsRow().contentFits());
        CHECK(c->routeRow().contentFits());
        CHECK_FALSE(overlaps(c->routeRow().getBounds(), c->sendsRow().getBounds()));
        CHECK(c->sendsRow().getRight() <= width);
        CHECK(text.rfind(kNorth + " ", 0) == 0);
        CHECK(text.find(kDots) == std::string::npos);
    }
    // Con 150 px ni el primer nombre cabe: sólo el número de envíos.
    c->setSize(150, c->getHeight());
    CHECK(c->sendsRow().text().toStdString() == kNorth + " 2");
}

// ---- CA3: «Va a» ----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws205 widget: tapping the route opens Va a and Sal 2 sends one order and no notice",
                 "[ws205][widget][rack][route]")
{
    Rig r;
    auto* c = r.column(2);
    REQUIRE(c != nullptr);
    CHECK(c->routeRow().text().toStdString() == kArrow + " Sal 1-2"); // ya se lee: 0 toques
    REQUIRE_FALSE(r.rack->routeMenuOpen());
    const int noticesBefore = r.notices();

    c->routeRow().onClick(); // toque 1
    REQUIRE(r.rack->routeMenuOpen());
    auto* panel = r.rack->routeMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(panel->title().toStdString() == "Va a: 2  Bajo DI");
    CHECK(panel->message().isEmpty());
    const auto& entries = panel->entries();
    // Sin salida, Sal 1, Sal 2, Sal 1-2 y, desde WS-166 (a), una línea y «+ Nuevo grupo…» (antes: 4, sin grupos en la
    // sesión de prueba).
    REQUIRE(entries.size() == 6);
    CHECK(entries[0].id == "route:none");
    CHECK(entries[1].id == "route:1");
    CHECK(entries[2].id == "route:2");
    CHECK(entries[3].id == "route:1,2");
    CHECK(entries[3].current);
    CHECK(entries[3].text.find(" " + kDot + " actual") != std::string::npos);
    for (const auto& e : entries) // ningún texto sale con doble codificación (UTF-8 leído como Latin-1 deja «Â» o «Ã»)
    {
        CHECK(e.text.find("\xC3\x82") == std::string::npos); // A circunfleja
        CHECK(e.text.find("\xC3\x83") == std::string::npos); // A tilde
    }
    for (const auto& e : entries)
    {
        CHECK_FALSE(e.dimmed);
        CHECK(e.enabled);
    }

    REQUIRE(r.rack->chooseRouteMenuEntry("route:2")); // toque 2
    CHECK_FALSE(r.rack->routeMenuOpen());
    CHECK(r.view(2).out == std::vector<int>{2});
    CHECK(r.column(2)->routeRow().text().toStdString() == kArrow + " Sal 2"); // la tira ya lo dice
    CHECK(r.notices() == noticesBefore);                                      // sin aviso redundante

    // Elegir la opción vigente no manda nada ni avisa.
    c->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    REQUIRE(r.rack->chooseRouteMenuEntry("route:2"));
    CHECK(r.view(2).out == std::vector<int>{2});
    CHECK(r.notices() == noticesBefore);
    // Una opción que no está en la lista no hace nada.
    c->routeRow().onClick();
    CHECK_FALSE(r.rack->chooseRouteMenuEntry("route:9"));
    CHECK(r.rack->routeMenuOpen());
    r.rack->closeRouteMenu();
    CHECK_FALSE(r.rack->routeMenuOpen());
    // Sin salida y vuelta a 1-2.
    c->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("route:none"));
    CHECK(r.column(2)->routeRow().text().toStdString() == "Sin salida");
    c->routeRow().onClick();
    REQUIRE(r.rack->chooseRouteMenuEntry("route:1,2"));
    CHECK(r.column(2)->routeRow().text().toStdString() == kArrow + " Sal 1-2");
    CHECK(r.notices() == noticesBefore);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: Va a on a channel whose output is missing offers it tagged and can repatch it",
                 "[ws205][widget][rack][route]")
{
    Rig r;
    auto* c = r.column(1);
    REQUIRE(c != nullptr);
    CHECK(c->routeRow().text().toStdString() == kArrow + " Sal 3 " + kDot + " no disponible");
    c->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    const auto& entries = r.rack->routeMenuPanel()->entries();
    REQUIRE(entries.size() == 7); // antes de WS-166 (a): 5, sin la línea ni «+ Nuevo grupo…»
    CHECK(entries[1].id == "route:3");
    CHECK(entries[1].current);
    CHECK(entries[1].text.find("no disponible") != std::string::npos);
    REQUIRE(r.rack->chooseRouteMenuEntry("route:1"));
    CHECK(r.view(1).out == std::vector<int>{1});
    CHECK(r.column(1)->routeRow().text().toStdString() == kArrow + " Sal 1");
    CHECK_FALSE(r.column(1)->routeRow().warn());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: with SHOW the route is read, Va a opens dimmed with the reason and nothing changes",
                 "[ws205][widget][rack][route][show]")
{
    Rig r;
    REQUIRE(r.engine->setShowMode(true) == CommandResult::Ok);
    auto* c = r.column(2);
    REQUIRE(c != nullptr);
    CHECK(c->routeRow().text().toStdString() == kArrow + " Sal 1-2"); // la ruta se lee con SHOW
    c->routeRow().onClick();
    REQUIRE(r.rack->routeMenuOpen());
    auto* panel = r.rack->routeMenuPanel();
    REQUIRE(panel != nullptr);
    CHECK(panel->message().toStdString() == routeShowReason());
    REQUIRE(panel->entries().size() == 6); // antes de WS-166 (a): 4; ahora con la línea y «+ Nuevo grupo…»
    for (const auto& e : panel->entries())
    {
        if (e.separator)
            continue;
        CHECK(e.dimmed);
        CHECK_FALSE(e.enabled);
        CHECK(e.reason == routeShowReason());
    }
    const int before = r.notices();
    REQUIRE(r.rack->chooseRouteMenuEntry("route:2"));
    CHECK_FALSE(r.rack->routeMenuOpen());
    CHECK(r.view(2).out == std::vector<int>{1, 2}); // nada cambió
    CHECK(r.notices() == before + 1);               // el único aviso: por qué no se puede
    const auto items = alertsprobe::rackNotices(*r.rack).queue().items();
    REQUIRE_FALSE(items.empty());
    CHECK(items.back().text == routeShowReason());
}

// ---- CA4: los envíos abren la Cadena
// ---------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws205 widget: tapping the sends opens the chain of that channel",
                 "[ws205][widget][rack][sends]")
{
    Rig r;
    auto* c = r.column(2);
    REQUIRE(c != nullptr);
    REQUIRE(c->sendsRow().isVisible());
    REQUIRE_FALSE(r.rack->chainVisible());
    c->sendsRow().onClick();
    REQUIRE(r.rack->chainVisible());
    REQUIRE(r.rack->chainView() != nullptr);
    CHECK(r.rack->chainView()->channel() == ch(2));
    CHECK_FALSE(r.rack->routeMenuOpen()); // y no abre «Va a»
}

// ---- CA5: ayuda ----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws205 widget: both footer zones have help that exists, is short and is linked",
                 "[ws205][widget][rack][help]")
{
    for (const char* id : {"rack.channel-route", "rack.channel-sends"})
    {
        INFO(id);
        const auto text = helpText(id);
        REQUIRE_FALSE(text.empty());
        CHECK(juce::String::fromUTF8(text.c_str()).length() <= 320);
    }
    CHECK(helpText("rack.channel-route").find("Va a") != std::string::npos);
    CHECK(helpText("rack.channel-sends").find("Cadena") != std::string::npos);
    Rig r;
    auto* c = r.column(2);
    REQUIRE(c != nullptr);
    REQUIRE(c->sendsRow().isVisible());
    CHECK(help::idOf(c->routeRow()) == "rack.channel-route");
    CHECK(help::idOf(c->sendsRow()) == "rack.channel-sends");
    // Lector de pantalla: cada celda dice qué es y qué pasa al tocarla.
    CHECK(c->routeRow().getTitle().startsWith("Salida del canal"));
    CHECK(c->sendsRow().getTitle().startsWith(juce::String::fromUTF8("Env\xC3\xADos del canal")));
}

// ---- lo que cambió respecto al pie anterior
// --------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws205 widget: the strip height counts one footer row whether or not the channel has sends",
                 "[ws205][widget][rack][layout]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO("densidad " << static_cast<int>(density));
        const auto m = layoutFor(density, TextScale::Normal);
        const int none = ChannelColumn::requiredHeight(density, 2, 0);
        const int some = ChannelColumn::requiredHeight(density, 2, 2);
        CHECK(some == none); // el pie es una sola fila: los envíos no suman altura
        CHECK(none == stripChrome(m) + m.faderMin + 2 * m.cardFull + m.cardGap + stripFooterHeight(m, 1));
        Rig r(density);
        CHECK(r.column(2)->requiredHeight() == some);
        CHECK(r.column(1)->requiredHeight() ==
              ChannelColumn::requiredHeight(density, static_cast<int>(r.view(1).slots.size()), 0));
    }
}
