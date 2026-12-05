// WS-210: botón «Miniaturas» de la Cadena, sobre el Rack completo con MockEngine (widgets JUCE sin ventana: nada en el
// escritorio, ninguna entrada simulada, ningún dispositivo). Cubre el botón (junto al zoom, objetivos táctiles, ayuda,
// icono propio, SHOW), el estado guardado en `ui-prefs.json`, el módulo alto con la miniatura del mock o el dibujo de
// familia (también con la celda «KEY» y en bypass), las peticiones (ninguna apagado, sólo lo visible, una por revisión
// y ancho), que el Rack ya no pide ni decodifica, el rótulo de Ajustes y «Ajustar». Nombres de TEST_CASE sólo ASCII.

#include "ChainTestSupport.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/DesignTokens.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SettingsView.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/ThumbnailLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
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

struct TempDir
{
    std::filesystem::path path;
    TempDir()
    {
        std::random_device rd;
        path = std::filesystem::temp_directory_path() / ("ws210w-" + std::to_string(rd()));
        std::filesystem::create_directories(path);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

/// Doce canales de directo, un bus y un canal «Multi» con seis ramas en paralelo (pl10..pl15).
///   2 Bajo [pl3 Comp bajo (con bus de key), pl4 EQ bajo (sin él)] · 14 Multi [seis plugins en paralelo]
SessionModel liveSession()
{
    SessionModel s;
    s.name = "Directo";
    s.audio.sampleRate = 48000.0;
    const char* names[] = {"Voz",     "Bajo",    "Bombo",    "Caja",   "Tom 1",   "Tom 2",
                           "Aereo L", "Aereo R", "Guitarra", "Teclas", "Coros R", "Coros L"};
    std::uint32_t id = 1;
    for (const char* name : names)
    {
        s.channels.push_back(makeChannel(id, name, static_cast<int>(id), static_cast<int>(id)));
        ++id;
    }
    s.channels[0].chain = {PluginId{1}, PluginId{2}};
    s.channels[1].chain = {PluginId{3}, PluginId{4}};
    ChannelModel bus = makeChannel(13, "Bus FX", 0, 1);
    bus.kind = ChannelKind::Bus;
    s.channels.push_back(bus);
    ChannelModel multi = makeChannel(14, "Multi", 1, 1);
    for (std::uint32_t n = 10; n < 16; ++n)
    {
        multi.chain.push_back(PluginId{n});
        multi.routing.push_back(link(epIn(), epPlugin(n)));
        multi.routing.push_back(link(epPlugin(n), epPre()));
    }
    s.channels.push_back(multi);
    s.plugins = {makePlugin(1, "EQ voz"),   makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "EQ bajo"),  makePlugin(10, "Plug 10"), makePlugin(11, "Plug 11"),
                 makePlugin(12, "Plug 12"), makePlugin(13, "Plug 13"), makePlugin(14, "Plug 14"),
                 makePlugin(15, "Plug 15")};
    s.plugins[2].sidechainChannels = 2; // «Comp bajo»: se sabe que tiene bus de key (celda «KEY»)
    s.plugins[3].sidechainChannels = 0; // «EQ bajo»: sin bus de key
    s.nextId.ch = 15;
    s.nextId.pl = 16;
    return s;
}

struct Rig
{
    explicit Rig(Density d = Density::Normal, std::uint32_t channel = 2, std::filesystem::path prefs = {},
                 int width = 0, int height = 0)
        : density(d)
    {
        engine = std::make_unique<MockEngine>(liveSession(), EditionLimits::unlimited());
        RackViewOptions options;
        options.density = d;
        options.animate = false;
        options.theme = ThemeMode::Dark;
        rack = std::make_unique<RackView>(*engine, options);
        if (!prefs.empty())
            rack->setUiPrefsDirectory(prefs); // antes de abrir la Cadena: ahí se lee lo guardado
        rack->setSize(width > 0 ? width : (d == Density::Touch ? 1280 : 1366), height > 0 ? height : 768);
        rack->showMode(Mode::Chain);
        chain = rack->chainView();
        REQUIRE(chain != nullptr);
        chain->setChannel(ch(channel));
    }

    int ctl() const
    {
        return controlHeight(density);
    }
    IconButton& button() const
    {
        return chain->thumbnailsButton();
    }
    /// Un toque en el botón «Miniaturas».
    void tapThumbs() const
    {
        button().onClick();
    }
    void publishAll(bool present = true) const
    {
        for (const auto& p : engine->session().plugins)
            engine->setThumbnail(p.id, present);
    }
    int requests() const
    {
        return engine->thumbnailRequestCount();
    }
    juce::Viewport& viewport() const
    {
        auto* v = chain->canvas().findParentComponentOfClass<juce::Viewport>();
        REQUIRE(v != nullptr);
        return *v;
    }
    /// ¿Cuántos nodos plugin tienen la caja (con miniatura) dentro del área visible del lienzo?
    int visiblePlugins() const
    {
        const auto view = viewport().getViewArea();
        int n = 0;
        for (const auto& node : chain->state().nodes)
            if (node.kind == ChainNodeKind::Plugin)
                if (const auto* box = chain->geometry().find(node.id);
                    box != nullptr &&
                    view.intersects(juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h)))
                    ++n;
        return n;
    }
    int hasImage() const
    {
        int n = 0;
        for (const auto& node : chain->state().nodes)
            if (node.kind == ChainNodeKind::Plugin && chain->canvas().paintsThumbnail(node.id))
                ++n;
        return n;
    }

    Density density;
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<RackView> rack;
    ChainView* chain = nullptr;
};

juce::Rectangle<int> rectOf(const IRect& r)
{
    return {r.x, r.y, r.w, r.h};
}

/// El lienzo pintado en una imagen, recortado a `area` (coordenadas del lienzo).
juce::Image snapshot(ChainCanvas& canvas, const IRect& area)
{
    return canvas.createComponentSnapshot(rectOf(area), true, 1.0f);
}

float brightest(const juce::Image& image)
{
    float best = 0.0f;
    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
            best = std::max(best, image.getPixelAt(x, y).getBrightness());
    return best;
}

int differingPixels(const juce::Image& a, const juce::Image& b)
{
    REQUIRE(a.getWidth() == b.getWidth());
    REQUIRE(a.getHeight() == b.getHeight());
    int n = 0;
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt(x, y) != b.getPixelAt(x, y))
                ++n;
    return n;
}

int visibleGraphButtons(ChainView& chain, std::vector<IconButton*>& out)
{
    for (auto* b : {&chain.previousButton(), &chain.nextButton(), &chain.toLinearButton(), &chain.zoomOutButton(),
                    &chain.zoomInButton(), &chain.thumbnailsButton(), &chain.addPluginButton(), &chain.fitButton(),
                    &chain.helpButton(), &chain.removeChannelButton()})
        if (b->isVisible())
            out.push_back(b);
    return static_cast<int>(out.size());
}
} // namespace

// ---- CA1: el botón
// ------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 button: Miniaturas sits next to the zoom, is a full touch target, has its own icon and help",
                 "[ws210][widget][button]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO((density == Density::Touch ? "tactil" : "normal"));
        Rig rig(density);
        auto& b = rig.button();
        auto& chain = *rig.chain;
        CHECK(b.isVisible());
        CHECK_FALSE(b.isToggled()); // empieza apagado
        CHECK_FALSE(chain.chainThumbnails());
        CHECK(b.getHeight() >= rig.ctl());
        CHECK(b.getWidth() >= rig.ctl());
        // Junto al zoom: entre «Ajustar» y «−», con el hueco normal entre botones.
        const int gap = metricsFor(density).gap;
        CHECK(b.getRight() <= chain.zoomOutButton().getX());
        CHECK(chain.zoomOutButton().getX() - b.getRight() <= 2 * gap);
        CHECK(chain.fitButton().getRight() <= b.getX());
        CHECK(b.getY() == chain.zoomOutButton().getY());
        CHECK(b.getHeight() == chain.zoomOutButton().getHeight());
        // Rótulo, nombre accesible y ayuda.
        CHECK(b.text() == "Miniaturas");
        CHECK(b.getTitle() == "Miniaturas de los plugins");
        CHECK(help::idOf(b) == "chain.thumbs");
        const auto* entry = help::find("chain.thumbs");
        REQUIRE(entry != nullptr);
        const juce::String helpText = juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size()));
        CHECK(helpText.length() <= 320);
        CHECK(helpText.containsIgnoreCase("captura"));
        CHECK(helpText.containsIgnoreCase("última vez"));
        CHECK(helpText.containsIgnoreCase("vista general"));
        // Un icono que no usa ningún otro botón de la barra.
        std::vector<IconButton*> bar;
        REQUIRE(visibleGraphButtons(chain, bar) >= 8);
        for (auto* other : bar)
            if (other != &b)
                CHECK(other->icon() != b.icon());
        // Ningún botón de la barra se pisa con otro.
        for (std::size_t i = 0; i < bar.size(); ++i)
            for (std::size_t j = i + 1; j < bar.size(); ++j)
                CHECK_FALSE(bar[i]->getBounds().intersects(bar[j]->getBounds()));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws210 button: with a narrow bar it keeps only the icon, still a full touch target",
                 "[ws210][widget][button]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(density, 2, {}, 700, 700);
        auto& b = rig.button();
        INFO((density == Density::Touch ? "tactil" : "normal"));
        CHECK(b.text().isEmpty());
        CHECK(b.getWidth() >= rig.ctl());
        CHECK(b.getHeight() >= rig.ctl());
        CHECK(b.getTitle() == "Miniaturas de los plugins"); // el nombre accesible no depende del rótulo
        std::vector<IconButton*> bar;
        visibleGraphButtons(*rig.chain, bar);
        for (std::size_t i = 0; i < bar.size(); ++i)
            for (std::size_t j = i + 1; j < bar.size(); ++j)
                CHECK_FALSE(bar[i]->getBounds().intersects(bar[j]->getBounds()));
    }
}

TEST_CASE_METHOD(JuceFixture, "ws210 button: a tap turns it on and off, the canvas grows and comes back identical",
                 "[ws210][widget][button]")
{
    Rig rig;
    auto& chain = *rig.chain;
    auto& canvas = chain.canvas();
    const int heightOff = canvas.contentHeight();
    std::vector<IRect> before;
    for (const auto& box : chain.geometry().boxes)
        before.push_back(box.rect);

    rig.tapThumbs();
    CHECK(chain.chainThumbnails());
    CHECK(rig.button().isToggled());
    CHECK(canvas.tallModules());
    CHECK(canvas.contentHeight() > heightOff);
    for (const auto& box : chain.geometry().boxes)
        CHECK(box.tall == (box.kind == ChainNodeKind::Plugin));

    rig.tapThumbs();
    CHECK_FALSE(chain.chainThumbnails());
    CHECK_FALSE(rig.button().isToggled());
    CHECK(canvas.contentHeight() == heightOff);
    REQUIRE(chain.geometry().boxes.size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i)
        CHECK(chain.geometry().boxes[i].rect == before[i]); // apagado: la geometría de antes, caja por caja
}

TEST_CASE_METHOD(JuceFixture, "ws210 button: it works with SHOW (a view option, not routing)",
                 "[ws210][widget][button]")
{
    Rig rig;
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    rig.chain->refresh();
    REQUIRE(rig.chain->showLocked());
    CHECK(rig.button().isEnabled());
    CHECK(rig.button().getAlpha() == 1.0f);
    rig.tapThumbs();
    CHECK(rig.chain->chainThumbnails());
    CHECK(rig.chain->canvas().tallModules());
    rig.tapThumbs();
    CHECK_FALSE(rig.chain->chainThumbnails());
}

// ---- CA1: el estado se guarda
// -----------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 prefs: the button state is saved in ui-prefs.json and comes back when the view is rebuilt",
                 "[ws210][widget][prefs]")
{
    TempDir dir;
    {
        Rig rig(Density::Normal, 2, dir.path);
        CHECK_FALSE(rig.chain->chainThumbnails()); // sin nada guardado: apagado
        rig.tapThumbs();
        REQUIRE(rig.chain->chainThumbnails());
        // Cerrar y volver a abrir la Cadena: sigue encendido.
        rig.rack->showMode(Mode::Rack);
        rig.rack->showMode(Mode::Chain);
        CHECK(rig.rack->chainView()->chainThumbnails());
        CHECK(rig.rack->chainView()->thumbnailsButton().isToggled());
    }
    {
        UiPrefs saved(dir.path);
        REQUIRE(saved.load());
        REQUIRE(saved.chainThumbnails.has_value());
        CHECK(*saved.chainThumbnails);
    }
    {
        Rig again(Density::Normal, 2, dir.path); // otra vista nueva, otro arranque
        CHECK(again.chain->chainThumbnails());
        CHECK(again.button().isToggled());
        CHECK(again.chain->canvas().tallModules());
        for (const auto& box : again.chain->geometry().boxes)
            CHECK(box.tall == (box.kind == ChainNodeKind::Plugin));
        again.tapThumbs(); // apagar también se guarda
        CHECK_FALSE(again.chain->chainThumbnails());
    }
    {
        UiPrefs saved(dir.path);
        REQUIRE(saved.load());
        REQUIRE(saved.chainThumbnails.has_value());
        CHECK_FALSE(*saved.chainThumbnails);
        Rig third(Density::Normal, 2, dir.path);
        CHECK_FALSE(third.chain->chainThumbnails());
    }
}

TEST_CASE_METHOD(JuceFixture, "ws210 prefs: a file without the key leaves the button off and keeps the other keys",
                 "[ws210][widget][prefs]")
{
    TempDir dir;
    {
        std::ofstream out(dir.path / UiPrefs::kFileName, std::ios::binary);
        out << R"({"version":1,"density":"touch","thumbnails":false})";
    }
    Rig rig(Density::Normal, 2, dir.path);
    CHECK_FALSE(rig.chain->chainThumbnails());
    rig.tapThumbs();
    UiPrefs saved(dir.path);
    REQUIRE(saved.load());
    CHECK(saved.chainThumbnails.value_or(false));
    REQUIRE(saved.density.has_value());
    CHECK(*saved.density == Density::Touch);
    REQUIRE(saved.showThumbnails.has_value());
    CHECK_FALSE(*saved.showThumbnails);
}

// ---- CA4: lo que se pinta
// ---------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 paint: the mock thumbnail is drawn when there is one, the family drawing when there is none",
                 "[ws210][widget][paint]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO((density == Density::Touch ? "tactil" : "normal"));
        Rig rig(density);
        rig.engine->setThumbnail(pl(3), true); // «Comp bajo» (con KEY) tiene captura; «EQ bajo» no
        rig.tapThumbs();
        auto& canvas = rig.chain->canvas();
        REQUIRE(rig.chain->geometry().find(plNode(3)) != nullptr);
        CHECK(canvas.hasThumbnail(pl(3)));
        CHECK(canvas.paintsThumbnail(plNode(3)));
        CHECK_FALSE(canvas.hasThumbnail(pl(4)));
        CHECK_FALSE(canvas.paintsThumbnail(plNode(4)));

        const auto idKey = nodeParts(*rig.chain->geometry().find(plNode(3)), false).identity;
        const auto idPlain = nodeParts(*rig.chain->geometry().find(plNode(4)), false).identity;
        REQUIRE_FALSE(idKey.empty());
        REQUIRE_FALSE(idPlain.empty());
        const auto withImage = snapshot(canvas, idKey);
        CHECK(brightest(withImage) > 0.7f); // las perillas del mock son casi blancas

        // Sin captura (el motor dice que ya no hay), el mismo sitio enseña el dibujo de familia: otra cosa.
        rig.engine->setThumbnail(pl(3), false);
        rig.chain->refresh();
        CHECK_FALSE(canvas.paintsThumbnail(plNode(3)));
        const auto fallback = snapshot(canvas, idKey);
        CHECK(differingPixels(withImage, fallback) > 100);

        // El plugin sin captura nunca deja la caja vacía: placa o dibujo con iniciales, distinto del fondo liso.
        const auto plain = snapshot(canvas, idPlain);
        const auto flat = tokensFor(ThemeMode::Dark).surface;
        int notFlat = 0;
        for (int y = 0; y < plain.getHeight(); ++y)
            for (int x = 0; x < plain.getWidth(); ++x)
                if (plain.getPixelAt(x, y) != juce::Colour(static_cast<juce::uint32>(flat)))
                    ++notFlat;
        CHECK(notFlat > 100);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws210 paint: a compressor with KEY <- 3 Bombo still shows its thumbnail and its KEY cell",
                 "[ws210][widget][paint][key]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        INFO((density == Density::Touch ? "tactil" : "normal"));
        Rig rig(density);
        REQUIRE(applyKeySource(*rig.engine, pl(3), ch(3)) == CommandResult::Ok);
        rig.engine->setThumbnail(pl(3), true);
        rig.tapThumbs();
        auto& chain = *rig.chain;
        chain.refresh();
        const auto* box = chain.geometry().find(plNode(3));
        REQUIRE(box != nullptr);
        const auto parts = nodeParts(*box, false);
        REQUIRE_FALSE(parts.key.empty());
        CHECK(chain.canvas().paintsThumbnail(plNode(3)));
        auto* cell = chain.canvas().keyCellFor(plNode(3));
        REQUIRE(cell != nullptr);
        CHECK(cell->displayText().contains("3 Bombo"));
        CHECK(cell->getBounds() == rectOf(box->keyCell));
        CHECK(cell->getHeight() >= rig.ctl());
        CHECK_FALSE(rectOf(parts.identity).intersects(cell->getBounds()));
        // Un toque en la celda abre «Key desde…», como antes.
        cell->onClick();
        CHECK(chain.overlayOpen());
        chain.closeOverlay();
    }
}

TEST_CASE_METHOD(JuceFixture, "ws210 paint: in bypass the thumbnail is dimmed", "[ws210][widget][paint]")
{
    Rig rig;
    rig.engine->setThumbnail(pl(4), true);
    rig.tapThumbs();
    auto& chain = *rig.chain;
    auto& canvas = chain.canvas();
    REQUIRE(canvas.paintsThumbnail(plNode(4)));
    const auto id = nodeParts(*chain.geometry().find(plNode(4)), false).identity;
    const float active = brightest(snapshot(canvas, id));
    REQUIRE(rig.engine->setBypass(pl(4), true) == CommandResult::Ok);
    chain.refresh();
    REQUIRE(canvas.paintsThumbnail(plNode(4)));
    const float bypassed = brightest(snapshot(canvas, id));
    CHECK(bypassed < active - 0.15f);
}

// ---- CA5: peticiones
// ----------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 requests: none while the button is off or the preference is No, even with captures published",
                 "[ws210][widget][requests]")
{
    Rig rig;
    rig.publishAll();
    rig.chain->refresh();
    rig.chain->syncThumbnails();
    CHECK(rig.requests() == 0); // botón apagado: nada
    CHECK(rig.hasImage() == 0);

    rig.rack->setShowThumbnails(false); // Ajustes en No
    rig.tapThumbs();
    rig.chain->syncThumbnails();
    CHECK(rig.chain->chainThumbnails());
    CHECK(rig.requests() == 0);
    CHECK(rig.hasImage() == 0); // el módulo alto enseña el dibujo de familia

    rig.rack->setShowThumbnails(true); // en Sí, ya se piden las de los plugins que se ven
    CHECK(rig.requests() == 2);
    CHECK(rig.hasImage() == 2);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws210 requests: only visible nodes, once per revision and width, and never in the overview",
                 "[ws210][widget][requests]")
{
    Rig rig(Density::Normal, 14); // seis ramas: no caben todas en 1366 x 768
    rig.publishAll();
    rig.chain->refresh();
    REQUIRE(rig.requests() == 0);
    rig.tapThumbs();
    const int visible = rig.visiblePlugins();
    REQUIRE(visible >= 1);
    REQUIRE(visible < 6);
    CHECK(rig.requests() == visible); // sólo los que se ven
    CHECK(rig.hasImage() == visible);
    const int widthAsked = rig.engine->lastThumbnailWidth();
    const auto* any = rig.chain->geometry().find(plNode(10));
    REQUIRE(any != nullptr);
    CHECK(widthAsked == thumbnailRequestWidth(nodeParts(*any, false).identity.w));

    // Volver a mirar no repite lo pedido.
    rig.chain->refresh();
    rig.chain->syncThumbnails();
    CHECK(rig.requests() == visible);

    // Al desplazarse hasta el final entran los demás: ahora sí, una vez cada uno.
    rig.chain->scrollTo(0, 100000);
    CHECK(rig.requests() == 6);
    CHECK(rig.hasImage() == 6);
    rig.chain->scrollTo(0, 0);
    rig.chain->syncThumbnails();
    CHECK(rig.requests() == 6);

    // Una revisión nueva de un solo plugin pide sólo ese.
    rig.engine->setThumbnail(pl(10), true);
    rig.chain->refresh();
    CHECK(rig.requests() == 7);

    // Más zoom, más ancho pintado: se vuelve a pedir lo que se ve con el ancho nuevo; volver a 100 % no pide nada.
    const int before = rig.requests();
    rig.chain->setZoomLevel(2);
    const int widthZoomed = rig.engine->lastThumbnailWidth();
    CHECK(widthZoomed >= widthAsked);
    CHECK(rig.requests() >= before);
    const int zoomed = rig.requests();
    rig.chain->setZoomLevel(0);
    CHECK(rig.requests() == zoomed);

    // Apagar el botón vacía el lienzo y no pide más, aunque haya revisiones nuevas.
    rig.tapThumbs();
    CHECK(rig.hasImage() == 0);
    rig.engine->setThumbnail(pl(11), true);
    rig.chain->refresh();
    CHECK(rig.requests() == zoomed);
    // Encenderlo otra vez recupera las imágenes ya pedidas sin repetir la petición.
    rig.engine->setThumbnail(pl(11), false);
    rig.chain->refresh();
    rig.tapThumbs();
    CHECK(rig.requests() == zoomed);
    CHECK(rig.hasImage() >= 1);
}

TEST_CASE_METHOD(JuceFixture, "ws210 requests: the overview shows no pictures and asks for nothing",
                 "[ws210][widget][requests]")
{
    Rig rig(Density::Normal, 14);
    rig.publishAll();
    rig.tapThumbs();
    REQUIRE(rig.requests() >= 1);
    const int before = rig.requests();
    rig.chain->fitToScreen(); // seis ramas altas no caben ni a 100 %: vista general
    REQUIRE(rig.chain->overview());
    CHECK(rig.hasImage() == 0);
    for (const auto& box : rig.chain->geometry().boxes)
        CHECK_FALSE(box.tall);
    CHECK(rig.requests() == before);
    CHECK_FALSE(rig.chain->canvas().paintsThumbnail(plNode(10)));
}

// ---- CA6: el Rack ya no pide ni decodifica miniaturas
// ------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture, "ws210 rack: the strips neither ask for nor decode thumbnails any more",
                 "[ws210][widget][rack]")
{
    for (const bool buttonOn : {false, true})
    {
        Rig rig(Density::Normal, 2);
        rig.publishAll();
        if (buttonOn)
            rig.tapThumbs();
        const int afterChain = rig.requests();
        rig.rack->showMode(Mode::Rack);
        rig.rack->setShowThumbnails(true);
        rig.rack->setShowThumbnails(false);
        rig.rack->setShowThumbnails(true);
        rig.engine->setThumbnail(pl(1), true); // una captura nueva con el Rack a la vista
        const int strips = static_cast<int>(rig.engine->state().channels.size());
        REQUIRE(strips >= 1);
        for (int i = 0; i < strips; ++i)
        {
            auto* column = rig.rack->column(i);
            REQUIRE(column != nullptr);
            CHECK(column->cards().thumbnails().decodeCount() == 0);
            CHECK(column->cards().thumbnailRequests().size() == 0);
        }
        CHECK(rig.requests() == afterChain); // el Rack no añadió ni una petición
    }
}

// ---- CA6: Ajustes
// -----------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 settings: the section is called Miniaturas de los plugins and its help names the chain",
                 "[ws210][widget][settings]")
{
    auto engine = std::make_unique<MockEngine>(liveSession(), EditionLimits::unlimited());
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1280, 900);
    shell.refresh(1000);
    shell.openSettings(SettingsSection::Appearance);
    const auto texts = shell.settings().contentTexts();
    CHECK(std::find(texts.begin(), texts.end(), juce::String("Miniaturas de los plugins")) != texts.end());
    CHECK(std::find(texts.begin(), texts.end(), juce::String("Miniaturas en el rack")) == texts.end());
    const bool explains = std::any_of(texts.begin(), texts.end(), [](const juce::String& t)
                                      { return t.contains("Cadena") && t.contains("Miniaturas"); });
    CHECK(explains);
    // La pantalla de plugin aún no enseña miniaturas (WS-209 c): ni Ajustes ni la ayuda lo prometen (QA de WS-210).
    CHECK(std::none_of(texts.begin(), texts.end(),
                       [](const juce::String& t) { return t.contains("pantalla de plugin"); }));
    CHECK(std::string(help::find("settings.thumbs-yes")->text).find("pantalla de plugin") == std::string::npos);
    // Las ayudas de Sí y No hablan de la captura y del dibujo de la familia, y siguen avisando del bloqueo con SHOW.
    const auto* yes = help::find("settings.thumbs-yes");
    const auto* no = help::find("settings.thumbs-no");
    REQUIRE((yes != nullptr && no != nullptr));
    CHECK(std::string(yes->text).find("Cadena") != std::string::npos);
    CHECK(std::string(yes->text).find("SHOW") != std::string::npos);
    CHECK(std::string(no->text).find("dibujo de la familia") != std::string::npos);
    CHECK(std::string(no->text).find("SHOW") != std::string::npos);
    CHECK(std::string(yes->text).size() <= 320);
    CHECK(std::string(no->text).size() <= 320);
    // La clave guardada no cambia: la preferencia sigue siendo `thumbnails`.
    TempDir dir;
    UiPrefs prefs(dir.path);
    prefs.showThumbnails = false;
    REQUIRE(prefs.save());
    std::ifstream in(prefs.file(), std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("\"thumbnails\": false") != std::string::npos);
}

// ---- CA7: «Ajustar»
// -----------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(JuceFixture,
                 "ws210 fit: Ajustar takes the button into account; a linear channel fits the same at 1366 x 768",
                 "[ws210][widget][fit]")
{
    // Canal lineal (1 Voz): el mismo zoom con y sin miniaturas.
    {
        Rig rig(Density::Normal, 1);
        rig.chain->fitToScreen();
        const double off = rig.chain->zoomFactor();
        const bool offOverview = rig.chain->overview();
        rig.tapThumbs();
        rig.chain->fitToScreen();
        CHECK(rig.chain->zoomFactor() == off);
        CHECK(rig.chain->overview() == offOverview);
    }
    // Seis ramas: con miniaturas el lienzo es más alto, así que «Ajustar» elige un zoom menor o igual.
    {
        Rig rig(Density::Normal, 14);
        rig.chain->fitToScreen();
        const double off = rig.chain->zoomFactor();
        rig.tapThumbs();
        rig.chain->fitToScreen();
        CHECK(rig.chain->zoomFactor() <= off);
        CHECK(rig.chain->overview()); // seis ramas altas no caben ni a 100 % en 768 px
    }
}

// ---- 08: el guion de uso con la fuente simulada (lo que se cuenta sale por «[08]» para la evidencia)
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE_METHOD(
    JuceFixture,
    "ws210 guion: turn the button on, see the pictures, close and reopen the view, turn it off with zero requests",
    "[ws210][widget][guion]")
{
    TempDir dir;
    {
        Rig rig(Density::Normal, 2, dir.path);
        rig.engine->setThumbnail(pl(3), true); // «Comp bajo» (con KEY) ya se abrió alguna vez; «EQ bajo» nunca
        std::cout << "[08] 1. Cadena del canal 2 Bajo (Comp bajo con KEY, EQ bajo), boton Miniaturas "
                  << (rig.chain->chainThumbnails() ? "encendido" : "apagado") << "; alto del lienzo "
                  << rig.chain->canvas().contentHeight() << " px; peticiones de miniatura " << rig.requests() << "\n";
        REQUIRE_FALSE(rig.chain->chainThumbnails());
        CHECK(rig.requests() == 0);

        rig.tapThumbs();
        REQUIRE(rig.chain->chainThumbnails());
        std::cout << "[08] 2. un toque en Miniaturas: modulos altos (" << rig.chain->geometry().find(plNode(3))->rect.h
                  << " px de alto cada uno), alto del lienzo " << rig.chain->canvas().contentHeight()
                  << " px; Comp bajo pinta la miniatura: "
                  << (rig.chain->canvas().paintsThumbnail(plNode(3)) ? "si" : "no")
                  << "; EQ bajo (sin captura) pinta el dibujo de familia: "
                  << (rig.chain->canvas().paintsThumbnail(plNode(4)) ? "no" : "si") << "; peticiones " << rig.requests()
                  << " (solo la del plugin que tiene captura)\n";
        CHECK(rig.chain->canvas().paintsThumbnail(plNode(3)));
        CHECK_FALSE(rig.chain->canvas().paintsThumbnail(plNode(4)));
        CHECK(rig.requests() == 1);

        rig.rack->showMode(Mode::Rack);
        rig.rack->showMode(Mode::Chain);
        std::cout << "[08] 3. cerrar la Cadena (Rack) y volver a abrirla: boton "
                  << (rig.rack->chainView()->chainThumbnails() ? "encendido" : "apagado") << ", peticiones nuevas "
                  << rig.requests() - 1 << "\n";
        CHECK(rig.rack->chainView()->chainThumbnails());
        CHECK(rig.requests() == 1);
    }
    {
        Rig again(Density::Normal, 2, dir.path); // otra sesion de la app: lo guardado en ui-prefs.json
        again.engine->setThumbnail(pl(3), true);
        std::cout << "[08] 4. otra vista nueva con la misma carpeta de preferencias: boton "
                  << (again.chain->chainThumbnails() ? "encendido" : "apagado") << " (clave chainThumbnails)\n";
        REQUIRE(again.chain->chainThumbnails());
        const int before = again.requests();
        again.tapThumbs();
        again.engine->setThumbnail(pl(4), true); // aparece una captura nueva con el boton apagado
        again.chain->refresh();
        again.chain->syncThumbnails();
        std::cout << "[08] 5. apagarlo: alto del lienzo vuelve a " << again.chain->canvas().contentHeight()
                  << " px; imagenes pintadas " << again.hasImage() << "; peticiones tras apagar "
                  << again.requests() - before << "\n";
        CHECK_FALSE(again.chain->chainThumbnails());
        CHECK(again.hasImage() == 0);
        CHECK(again.requests() == before);
    }
}

// ---- Bug del doble panel (beta.15): «...» abre SOLO el menú, sin el panel lateral de la selección
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
void tapMenuButton(Rig& rig, NodeId node)
{
    const auto* box = rig.chain->geometry().find(node);
    REQUIRE(box != nullptr);
    rig.chain->tapCanvas(box->menuButton.x + box->menuButton.w / 2, box->menuButton.y + box->menuButton.h / 2);
}

WsButton* optionsButton(ChainView& chain)
{
    for (int i = 0; i < chain.sidePanel().buttonCount(); ++i)
        if (chain.sidePanel().button(i)->text().startsWith("Opciones"))
            return chain.sidePanel().button(i);
    return nullptr;
}
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "ws213 double panel: tapping the dots opens only the menu, no selection and no side panel",
                 "[ws213][widget][menu]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(density);
        auto& chain = *rig.chain;
        REQUIRE_FALSE(chain.sidePanelVisible());
        tapMenuButton(rig, plNode(3));
        CHECK(chain.overlayOpen());
        CHECK(chain.overlayEntries().size() >= 4); // Bypass, + Rama, + Plugin detras, Quitar
        CHECK_FALSE(chain.sidePanelVisible());
        CHECK(chain.selectedNode() == NodeId{});
        chain.closeOverlay(); // Cancelar
        CHECK_FALSE(chain.overlayOpen());
        CHECK_FALSE(chain.sidePanelVisible()); // nada que no estuviera antes
        CHECK(chain.selectedNode() == NodeId{});

        // Elegir una accion tampoco deja el panel abierto.
        tapMenuButton(rig, plNode(4));
        REQUIRE(chain.overlayOpen());
        REQUIRE(chain.chooseEntry("bypass"));
        CHECK_FALSE(chain.overlayOpen());
        CHECK_FALSE(chain.sidePanelVisible());
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws213 double panel: a panel open for another node closes, the one for the same node returns",
                 "[ws213][widget][menu]")
{
    Rig rig;
    auto& chain = *rig.chain;
    chain.selectNode(plNode(4));
    REQUIRE(chain.sidePanelVisible());
    tapMenuButton(rig, plNode(3)); // otro nodo: el panel se cierra
    CHECK(chain.overlayOpen());
    CHECK_FALSE(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == NodeId{});
    chain.closeOverlay();
    CHECK_FALSE(chain.sidePanelVisible());

    chain.selectNode(plNode(3));
    REQUIRE(chain.sidePanelVisible());
    tapMenuButton(rig, plNode(3)); // el mismo nodo: el panel se retira y vuelve al cerrar
    CHECK(chain.overlayOpen());
    CHECK_FALSE(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == plNode(3));
    chain.closeOverlay();
    CHECK(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == plNode(3));
}

TEST_CASE_METHOD(JuceFixture, "ws213 double panel: the other cells of the module never open the side panel",
                 "[ws213][widget][menu]")
{
    Rig rig;
    auto& chain = *rig.chain;
    auto* bypass = chain.canvas().bypassFor(plNode(3));
    REQUIRE(bypass != nullptr);
    bypass->onClick();
    CHECK_FALSE(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == NodeId{});
    auto* eye = chain.canvas().eyeFor(plNode(3));
    if (eye != nullptr && eye->onClick)
        eye->onClick();
    CHECK_FALSE(chain.sidePanelVisible());
    auto* key = chain.canvas().keyCellFor(plNode(3));
    REQUIRE(key != nullptr);
    key->onClick();
    CHECK(chain.overlayOpen());
    CHECK_FALSE(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == NodeId{});
    chain.closeOverlay();
    CHECK_FALSE(chain.sidePanelVisible());
    auto* patch = chain.canvas().patchCellFor(inNode(2));
    REQUIRE(patch != nullptr);
    patch->onClick();
    CHECK(chain.overlayOpen());
    CHECK_FALSE(chain.sidePanelVisible());
    CHECK(chain.selectedNode() == NodeId{});
    chain.closeOverlay();
    CHECK_FALSE(chain.sidePanelVisible());
}

TEST_CASE_METHOD(JuceFixture, "ws213 double panel: Opciones in the side panel opens the same menu as the dots",
                 "[ws213][widget][menu]")
{
    Rig rig;
    auto& chain = *rig.chain;
    tapMenuButton(rig, plNode(3));
    std::vector<std::string> viaDots;
    for (const auto& e : chain.overlayEntries())
        viaDots.push_back(e.id);
    chain.closeOverlay();

    chain.selectNode(plNode(3));
    auto* options = optionsButton(chain);
    REQUIRE(options != nullptr);
    options->onClick();
    REQUIRE(chain.overlayOpen());
    std::vector<std::string> viaPanel;
    for (const auto& e : chain.overlayEntries())
        viaPanel.push_back(e.id);
    CHECK(viaPanel == viaDots);
    CHECK_FALSE(chain.sidePanelVisible()); // un solo panel a la vez
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws213 cells: every cell of the module does only its own thing; only the body opens the selection panel",
    "[ws213][widget][menu]")
{
    enum class Cell
    {
        Dots,
        Bypass,
        Eye,
        Key,
        Patch,
        Body
    };
    for (const auto density : {Density::Normal, Density::Touch})
        for (const bool thumbs : {false, true})
            for (const auto cell : {Cell::Dots, Cell::Bypass, Cell::Eye, Cell::Key, Cell::Patch, Cell::Body})
            {
                Rig rig(density);
                auto& chain = *rig.chain;
                int eyeCalls = 0;
                chain.onToggleEye = [&eyeCalls](PluginId) { ++eyeCalls; }; // sin ventanas flotantes reales
                if (thumbs)
                    rig.tapThumbs();
                INFO((std::string(density == Density::Touch ? "tactil" : "normal") +
                      (thumbs ? " con miniaturas" : " sin miniaturas") + " celda " +
                      std::to_string(static_cast<int>(cell))));
                const NodeId before = chain.selectedNode();
                REQUIRE(before == NodeId{});
                const auto* box = chain.geometry().find(plNode(3));
                REQUIRE(box != nullptr);
                switch (cell)
                {
                case Cell::Dots:
                    chain.tapCanvas(box->menuButton.x + box->menuButton.w / 2,
                                    box->menuButton.y + box->menuButton.h / 2);
                    break;
                case Cell::Bypass:
                    REQUIRE(chain.canvas().bypassFor(plNode(3)) != nullptr);
                    chain.canvas().bypassFor(plNode(3))->onClick();
                    break;
                case Cell::Eye:
                    REQUIRE(chain.canvas().eyeFor(plNode(3)) != nullptr);
                    chain.canvas().eyeFor(plNode(3))->onClick();
                    break;
                case Cell::Key:
                    REQUIRE(chain.canvas().keyCellFor(plNode(3)) != nullptr);
                    chain.canvas().keyCellFor(plNode(3))->onClick();
                    break;
                case Cell::Patch:
                    REQUIRE(chain.canvas().patchCellFor(inNode(2)) != nullptr);
                    chain.canvas().patchCellFor(inNode(2))->onClick();
                    break;
                case Cell::Body:
                {
                    const auto p = nodeParts(*box, false).title; // el nombre: el cuerpo del módulo
                    chain.tapCanvas(p.x + p.w / 2, p.y + p.h / 2);
                    break;
                }
                }
                const bool overlay = chain.overlayOpen();
                const bool panel = chain.sidePanelVisible();
                switch (cell)
                {
                case Cell::Dots:
                case Cell::Key:
                case Cell::Patch:
                    CHECK(overlay); // exactamente uno: la lista de la celda
                    CHECK_FALSE(panel);
                    CHECK(chain.selectedNode() == before);
                    break;
                case Cell::Bypass:
                case Cell::Eye:
                    CHECK_FALSE(overlay); // ninguno: la celda actúa y nada más
                    CHECK_FALSE(panel);
                    CHECK(chain.selectedNode() == before);
                    break;
                case Cell::Body:
                    CHECK_FALSE(overlay); // exactamente uno: el panel de la selección
                    CHECK(panel);
                    CHECK(chain.selectedNode() == plNode(3));
                    break;
                }
                CHECK(eyeCalls == (cell == Cell::Eye ? 1 : 0));
                // Cerrar lo que se abrió no deja nada que no estuviera antes.
                chain.closeOverlay();
                CHECK_FALSE(chain.overlayOpen());
                CHECK(chain.sidePanelVisible() == (cell == Cell::Body));
            }
}
