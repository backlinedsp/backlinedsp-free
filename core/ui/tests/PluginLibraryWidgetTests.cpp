// WS-033: biblioteca de plugins con widgets JUCE sin ventana, conectada a MockEngine. Cubre la lista, la busqueda, los
// filtros, los favoritos, el detalle, el modo elegir, SHOW, el limite de Free, el escaneo, la lista negra, los estados
// vacios, los objetivos tactiles y el flujo "(+)" -> biblioteca -> slot. Nombres sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <utility>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::unique_ptr<MockEngine> loadEngine(EditionLimits limits = EditionLimits::unlimited())
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    const bool ok = MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::FixtureOnly, limits, engine, error);
    INFO(error);
    REQUIRE(ok);
    return engine;
}

struct Screen
{
    explicit Screen(MockEngine& e, Density d = Density::Normal, ThemeMode mode = ThemeMode::Dark,
                    IPluginLibrarySource* library = nullptr)
        : engine(e), view(e, library != nullptr ? *library : static_cast<IPluginLibrarySource&>(e), prefs)
    {
        view.setStyle(Theme(mode), d);
        view.setSize(1280, 720);
        engine.setLibraryListener([this] { view.refresh(); });
        view.onResult = [this](CommandResult r, const juce::String& text)
        {
            last = r;
            if (text.isNotEmpty())
                okText = text;
        };
        view.onStatus = [this](const juce::String& s, NoticeClass) { status = s; };
        view.onPicked = [this] { picked = true; };
        view.refresh();
    }
    ~Screen()
    {
        engine.setLibraryListener({});
    }
    MockEngine& engine;
    LibraryPrefs prefs;
    PluginLibraryView view;
    CommandResult last = CommandResult::Ok;
    juce::String okText, status;
    bool picked = false;
};

/// Biblioteca vacia: catalogo sin plugins ni lista negra.
class EmptyLibrary final : public IPluginLibrarySource
{
public:
    const std::vector<PluginDescription>& catalog() const override
    {
        return catalog_;
    }
    const ScannerState& scanner() const override
    {
        return scanner_;
    }
    std::vector<BlacklistEntry> blacklist() const override
    {
        return {};
    }
    CommandResult startScan(bool) override
    {
        return CommandResult::Ok;
    }
    CommandResult cancelScan() override
    {
        return CommandResult::NoChange;
    }
    CommandResult unblacklist(const std::string&) override
    {
        return CommandResult::NotFound;
    }
    CommandResult addPlugin(ChannelId, const PluginRef&, int) override
    {
        return CommandResult::Unsupported;
    }
    void setLibraryListener(std::function<void()>) override
    {
    }
    ScannerState scanner_;

private:
    std::vector<PluginDescription> catalog_;
};

void click(WsButton& b)
{
    REQUIRE(b.onClick);
    b.onClick();
}

fs::path tempDir(const char* name)
{
    const auto path = fs::temp_directory_path() / (std::string("backlinedsp-ws033-ui-") + name);
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
    return path;
}

void pump(int ms)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "PluginsUI: la lista muestra todo el catalogo y las pestanas cuentan",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const int total = static_cast<int>(engine->catalog().size());
    CHECK(s.view.rowCount() == total);
    CHECK(s.view.pluginsTabButton().text() == "Plugins (" + juce::String(total) + ")");
    CHECK(s.view.failedTabButton().text() == "Fallaron (2)");
    REQUIRE(s.view.rowPlugin(0) != nullptr);
    CHECK(s.view.rowPlugin(total) == nullptr);
    CHECK(s.view.selectedPlugin() == nullptr);
    CHECK_FALSE(s.view.chooseButton().isVisible()); // sin seleccion no hay que elegir
    CHECK(s.view.emptyMessage().isEmpty());
    CHECK(s.view.chipCount() >= 10);
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: la busqueda filtra al escribir y el boton x la borra",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const int total = s.view.rowCount();
    CHECK_FALSE(s.view.clearSearchButton().isVisible());

    // Camino real del teclado: el editor avisa de forma asincrona.
    s.view.searchEditor().setText("BRUJULA", true);
    pump(60);
    CHECK(s.view.filter().query == "BRUJULA");
    CHECK(s.view.rowCount() > 0);
    CHECK(s.view.rowCount() < total);
    CHECK(s.view.pluginsTabButton().text().contains(" de "));
    CHECK(s.view.clearSearchButton().isVisible());

    click(s.view.clearSearchButton());
    CHECK(s.view.filter().query.empty());
    CHECK(s.view.searchEditor().getText().isEmpty());
    CHECK(s.view.rowCount() == total);

    s.view.setQuery("zzzz");
    CHECK(s.view.rowCount() == 0);
    CHECK(s.view.emptyMessage().contains(juce::String::fromUTF8("Ningún plugin coincide")));
    CHECK(s.view.clearFiltersButton().isVisible());
    click(s.view.clearFiltersButton());
    CHECK(s.view.rowCount() == total);
    CHECK_FALSE(s.view.clearFiltersButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: los chips de filtro se combinan y tocar el activo lo quita",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const int total = s.view.rowCount();

    auto* vst3 = s.view.chipByText("VST3");
    auto* reverb = s.view.chipByText("Reverb");
    auto* vendor = s.view.chipByText(juce::String::fromUTF8("Horizonte FX"));
    REQUIRE(vst3 != nullptr);
    REQUIRE(reverb != nullptr);
    REQUIRE(vendor != nullptr);

    click(*vst3);
    CHECK(vst3->isSelected());
    const int onlyVst3 = s.view.rowCount();
    CHECK(onlyVst3 < total);
    click(*reverb);
    const int vst3Reverb = s.view.rowCount();
    CHECK(vst3Reverb < onlyVst3);
    CHECK(vst3Reverb > 0);
    click(*vendor);
    CHECK(s.view.rowCount() == 1); // Reverb Camara
    CHECK(s.view.rowPlugin(0)->ref.name == juce::String::fromUTF8("Reverb Cámara").toStdString());
    CHECK(s.view.filter().format.has_value());
    CHECK(s.view.filter().category == "Reverb");
    CHECK(s.view.filter().vendor == "Horizonte FX");

    click(*vendor); // tocar el activo lo quita
    CHECK_FALSE(vendor->isSelected());
    CHECK(s.view.rowCount() == vst3Reverb);
    click(*reverb);
    click(*vst3);
    CHECK(s.view.rowCount() == total);
    CHECK_FALSE(s.view.filter().active());
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: la estrella guarda el favorito y el chip Favoritos lo filtra",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    const auto key = keyOf(s.view.rowPlugin(4)->ref);
    CHECK_FALSE(s.prefs.isFavorite(key));
    s.view.toggleFavoriteRow(4);
    CHECK(s.prefs.isFavorite(key));
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.okText.contains(juce::String::fromUTF8("favoritos")));

    click(*s.view.chipByText("Favoritos"));
    REQUIRE(s.view.rowCount() == 1);
    CHECK(keyOf(s.view.rowPlugin(0)->ref) == key);

    s.view.toggleFavoriteRow(0); // quitarlo con el filtro activo vacia la lista
    CHECK_FALSE(s.prefs.isFavorite(key));
    CHECK(s.view.rowCount() == 0);
    CHECK(s.view.emptyMessage().contains(juce::String::fromUTF8("Aún no hay favoritos")));

    click(*s.view.chipByText("Favoritos"));
    CHECK(s.view.rowCount() == static_cast<int>(engine->catalog().size()));
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: elegir una fila muestra el detalle y los botones de accion",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.selectRow(2);
    REQUIRE(s.view.selectedPlugin() != nullptr);
    CHECK(s.view.selectedPlugin() == s.view.rowPlugin(2));
    CHECK(s.view.selectedRow() == 2);
    // WS-078: en modo explorar la vista previa ofrece «Añadir a: n · Nombre» (un botón por canal) y no el botón único.
    REQUIRE(s.view.addToButtonCount() == static_cast<int>(engine->state().channels.size()));
    CHECK(s.view.addToButton(0)->isVisible());
    CHECK_FALSE(s.view.chooseButton().isVisible());

    // La seleccion sobrevive a un filtro que la deja dentro y se pierde si la deja fuera.
    const auto name = juce::String::fromUTF8(s.view.selectedPlugin()->ref.name.c_str());
    s.view.setQuery(name.substring(0, 4));
    CHECK(s.view.selectedPlugin() != nullptr);
    s.view.setQuery("zzzz");
    CHECK(s.view.selectedPlugin() == nullptr);
    CHECK_FALSE(s.view.chooseButton().isVisible());
    CHECK_FALSE(s.view.addToButton(0)->isVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: modo explorar anade el plugin al final del canal elegido con su boton",
                 "[ui][plugins][widget][add]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.selectRow(0);
    const auto name = std::string(s.view.selectedPlugin()->ref.name);
    CHECK(s.view.browseChannel() == ChannelId{1});
    s.view.stepBrowseChannel(1);
    CHECK(s.view.browseChannel() == ChannelId{2});
    s.view.stepBrowseChannel(-2); // da la vuelta por el principio
    CHECK(s.view.browseChannel() == ChannelId{4});
    s.view.stepBrowseChannel(2);
    CHECK(s.view.browseChannel() == ChannelId{2});

    const auto before = engine->state().channels[1].slots.size();
    click(*s.view.addToButton(1)); // «Añadir a: 2 · …» (WS-078)
    CHECK(s.last == CommandResult::Ok);
    REQUIRE(engine->state().channels[1].slots.size() == before + 1);
    CHECK(engine->state().channels[1].slots.back().label == name);
    CHECK_FALSE(s.picked); // explorar no vuelve al Rack
    CHECK(s.okText.contains(juce::String::fromUTF8("añadido a Canal 2")));
    CHECK(s.prefs.recentRank(keyOf(s.view.selectedPlugin()->ref)) == 0);
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: modo elegir carga en el hueco del destino y avisa para volver al Rack",
                 "[ui][plugins][widget][add]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.setPickTarget(PluginLibraryView::PickTarget{ChannelId{1}, 1});
    s.view.selectRow(3);
    CHECK_FALSE(s.view.addToButton(0)->isVisible()); // el destino ya esta decidido
    CHECK(s.view.chooseButton().text() == "Elegir");
    const auto name = std::string(s.view.selectedPlugin()->ref.name);
    const auto before = engine->state().channels[0].slots.size();
    const auto otherBefore = engine->state().channels[1].slots.size();

    click(s.view.chooseButton());
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.picked);
    REQUIRE(engine->state().channels[0].slots.size() == before + 1);
    CHECK(engine->state().channels[0].slots[1].label == name);
    // Los demas canales no se tocan.
    CHECK(engine->state().channels[1].slots.size() == otherBefore);
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: con SHOW el boton queda atenuado y cargar devuelve Locked",
                 "[ui][plugins][widget][show]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    s.view.setPickTarget(PluginLibraryView::PickTarget{ChannelId{1}, 0});
    s.view.selectRow(0);
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    s.view.refresh();
    CHECK(s.view.showLocked());
    CHECK(s.view.chooseButton().getAlpha() < 1.0f);
    CHECK(s.view.chooseButton().text().contains("SHOW"));

    const auto before = engine->state().channels;
    click(s.view.chooseButton());
    CHECK(s.last == CommandResult::Locked);
    CHECK_FALSE(s.picked);
    CHECK(engine->state().channels == before);

    // Escanear sigue permitido, pero avisa.
    s.status = {};
    s.view.startScan(false);
    CHECK(s.last == CommandResult::Ok);
    CHECK(s.status.contains("SHOW"));
    CHECK(engine->scanner().running);

    REQUIRE(engine->setShowMode(false) == CommandResult::Ok);
    s.view.refresh();
    CHECK(s.view.chooseButton().getAlpha() == 1.0f);
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: con el limite de Free alcanzado cargar devuelve LimitReached",
                 "[ui][plugins][widget][limits]")
{
    auto engine = loadEngine(kReferenceLimits);
    Screen s(*engine);
    s.view.selectRow(0);
    REQUIRE(s.view.addToButtonCount() == 4);
    while (engine->session().plugins.size() < 5) // llena el cupo de referencia (5 plugins) en el canal 4
    {
        click(*s.view.addToButton(3));
        REQUIRE(s.last == CommandResult::Ok);
    }
    s.view.refresh();
    CHECK(s.view.addToButton(3)->getAlpha() < 1.0f); // ya no caben mas: se atenua
    const auto before = engine->state().channels;
    click(*s.view.addToButton(3));
    CHECK(s.last == CommandResult::LimitReached);
    CHECK(engine->state().channels == before);
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: la pestana Fallaron lista la lista negra y Reintentar la vacia",
                 "[ui][plugins][widget][scan]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    click(s.view.failedTabButton());
    CHECK(s.view.tab() == PluginLibraryView::Tab::Failed);
    REQUIRE(s.view.rowCount() == 2);
    REQUIRE(s.view.rowFailure(0) != nullptr);
    CHECK(s.view.rowFailure(0)->reason == "crashed");
    CHECK(s.view.rowPlugin(0) == nullptr); // en esta pestana no hay plugins
    CHECK(s.view.failedTabButton().isSelected());
    CHECK_FALSE(s.view.chooseButton().isVisible());

    const auto path = s.view.rowFailure(0)->path;
    s.view.retryRow(0);
    CHECK(s.last == CommandResult::Ok);
    CHECK(engine->blacklist().size() == 1);
    CHECK(s.view.rowCount() == 1);
    CHECK(s.view.failedTabButton().text() == "Fallaron (1)");
    CHECK(engine->scanner().running); // reintentar escanea otra vez
    for (const auto& e : engine->blacklist())
        CHECK(e.path != path);

    click(s.view.pluginsTabButton());
    CHECK(s.view.tab() == PluginLibraryView::Tab::Plugins);
    CHECK(s.view.rowCount() == static_cast<int>(engine->catalog().size()));
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: escaneando se ofrece Cancelar y al terminar vuelven los botones de escanear",
                 "[ui][plugins][widget][scan]")
{
    auto engine = loadEngine();
    Screen s(*engine);
    CHECK(s.view.scanButton().isVisible());
    CHECK(s.view.scanAllButton().isVisible());
    CHECK_FALSE(s.view.cancelButton().isVisible());

    click(s.view.scanAllButton());
    CHECK(engine->scanner().running);
    CHECK(s.view.cancelButton().isVisible());
    CHECK_FALSE(s.view.scanButton().isVisible());
    CHECK_FALSE(s.view.scanAllButton().isVisible());

    double t = 1.0;
    int lastDone = 0;
    for (int i = 0; i < 40; ++i)
    {
        engine->update(t += 1.0 / 30.0);
        CHECK(engine->scanner().filesDone >= lastDone); // nunca retrocede
        lastDone = engine->scanner().filesDone;
    }
    CHECK(engine->scanner().running);
    CHECK(lastDone > 0);

    click(s.view.cancelButton());
    CHECK_FALSE(engine->scanner().running);
    CHECK(engine->scanner().lastSummary->cancelled);
    CHECK(s.view.scanButton().isVisible());
    CHECK_FALSE(s.view.cancelButton().isVisible());

    click(s.view.scanButton()); // y se puede terminar uno entero
    for (int i = 0; i < 400 && engine->scanner().running; ++i)
        engine->update(t += 1.0 / 30.0);
    CHECK_FALSE(engine->scanner().running);
    CHECK_FALSE(engine->scanner().lastSummary->cancelled);
    CHECK(s.view.scanButton().isVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: sin plugins se invita a escanear y sin fallos se dice",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    EmptyLibrary empty;
    Screen s(*engine, Density::Normal, ThemeMode::Dark, &empty);
    CHECK(s.view.rowCount() == 0);
    CHECK(s.view.emptyMessage().startsWith("Sin plugins: escanea"));
    CHECK(s.view.pluginsTabButton().text() == "Plugins (0)");
    CHECK(s.view.failedTabButton().text() == "Fallaron (0)");
    s.view.showTab(PluginLibraryView::Tab::Failed);
    CHECK(s.view.emptyMessage().contains(juce::String::fromUTF8("Ningún archivo falló")));

    empty.scanner_.running = true;
    s.view.showTab(PluginLibraryView::Tab::Plugins);
    s.view.refresh();
    CHECK(s.view.emptyMessage().contains(juce::String::fromUTF8("Escaneando")));
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: todos los objetivos tocables miden 44 px en Normal y 56 px en Tactil",
                 "[ui][plugins][widget][touch]")
{
    for (const auto [density, minimum] : {std::pair{Density::Normal, 44}, std::pair{Density::Touch, 56}})
    {
        auto engine = loadEngine();
        Screen s(*engine, density, ThemeMode::Dark);
        s.view.setSize(1280, density == Density::Touch ? 900 : 720);
        s.view.setPickTarget(std::nullopt);
        s.view.selectRow(1);
        s.view.setQuery("a"); // deja visible el boton de borrar y el de quitar filtros
        s.view.selectRow(0);
        REQUIRE(s.view.selectedRow() == 0);

        INFO("densidad " << (density == Density::Touch ? "tactil" : "normal"));
        CHECK(s.view.rowHeight() >= minimum);
        CHECK(s.view.starHitWidth() >= minimum);
        CHECK(s.view.searchEditor().getHeight() >= minimum);
        // WS-078: «Añadir a: n · Nombre» sustituye al botón único y al selector de canal del detalle.
        for (int i = 0; i < s.view.addToButtonCount(); ++i)
        {
            REQUIRE(s.view.addToButton(i)->isVisible());
            CHECK(s.view.addToButton(i)->getHeight() >= minimum);
            CHECK(s.view.addToButton(i)->getWidth() >= minimum);
        }
        for (auto* b :
             {&s.view.closeButton(), &s.view.clearSearchButton(), &s.view.pluginsTabButton(), &s.view.failedTabButton(),
              &s.view.scanButton(), &s.view.scanAllButton(), &s.view.clearFiltersButton(), &s.view.filtersButton()})
        {
            INFO(b->getTitle());
            REQUIRE(b->isVisible());
            CHECK(b->getHeight() >= minimum);
            CHECK(b->getWidth() >= minimum);
        }
        for (int i = 0; i < s.view.chipCount(); ++i)
        {
            CHECK(s.view.chip(i)->getHeight() >= minimum);
            CHECK(s.view.chip(i)->getWidth() >= minimum);
        }
        s.engine.startScan(false);
        s.view.refresh();
        CHECK(s.view.cancelButton().isVisible());
        CHECK(s.view.cancelButton().getHeight() >= minimum);
        CHECK(s.view.cancelButton().getWidth() >= minimum);
    }
}

TEST_CASE_METHOD(JuceFixture, "PluginsUI: tema claro y densidades se aplican sin romper la lista",
                 "[ui][plugins][widget]")
{
    auto engine = loadEngine();
    Screen s(*engine, Density::Touch, ThemeMode::Light);
    s.view.selectRow(1);
    CHECK(s.view.rowCount() == static_cast<int>(engine->catalog().size()));
    const int touchHeight = s.view.rowHeight();
    CHECK(touchHeight >= 56);
    s.view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
    CHECK(s.view.rowHeight() >= 44);
    CHECK(s.view.rowHeight() < touchHeight);   // WS-078: la tarjeta llena es mas baja en Normal que en Tactil
    CHECK(s.view.selectedPlugin() != nullptr); // el estilo no pierde la seleccion
    CHECK(s.view.rowCount() == static_cast<int>(engine->catalog().size()));
}

// ---------------------------------------------------------------------------------------------------------------------
// Flujo "(+)" -> biblioteca en modo elegir -> plugin en el slot
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
struct RackScreen
{
    explicit RackScreen(MockEngine& e, const fs::path& prefsDir = {}, bool withLibrary = true)
        : engine(e), rack(e, RackViewOptions{Density::Normal, ThemeMode::Dark, false})
    {
        if (withLibrary)
            rack.setPluginLibrary(&e, prefsDir);
        rack.setSize(1280, 720);
    }
    MockEngine& engine;
    RackView rack;
};
} // namespace

TEST_CASE_METHOD(JuceFixture,
                 "PluginsFlow: el (+) de un slot abre la biblioteca en modo elegir y el plugin cae en ese canal",
                 "[ui][plugins][widget][flow]")
{
    auto engine = loadEngine();
    RackScreen s(*engine);
    REQUIRE(s.rack.columnCount() >= 2);
    const auto before = engine->state().channels[1].slots.size();
    CHECK_FALSE(s.rack.pluginsVisible());

    s.rack.column(1)->addZone().onClick(); // lo mismo que tocar "Anadir plugin"
    REQUIRE(s.rack.pluginsVisible());
    REQUIRE(s.rack.pluginsView() != nullptr);
    const auto& target = s.rack.pluginsView()->pickTarget();
    REQUIRE(target.has_value());
    CHECK(target->channel == ChannelId{2});
    CHECK(target->gap == static_cast<int>(before));            // al final de la cadena
    CHECK(engine->state().channels[1].slots.size() == before); // abrir no carga nada todavia

    CHECK(s.rack.runAction("plugins:select:5") == "ok");
    const auto name = s.rack.pluginsView()->selectedPlugin()->ref.name;
    CHECK(s.rack.runAction("plugins:pick") == "ok");
    REQUIRE(engine->state().channels[1].slots.size() == before + 1);
    CHECK(engine->state().channels[1].slots.back().label == name);
    CHECK_FALSE(s.rack.pluginsVisible());                       // vuelve al Rack
    CHECK(s.rack.column(1)->view().slots.size() == before + 1); // y la columna ya lo muestra
    CHECK(engine->state().channels[0].slots.size() == 2);       // el resto de canales, igual
}

TEST_CASE_METHOD(JuceFixture, "PluginsFlow: la accion plus y el hueco indicado respetan el destino",
                 "[ui][plugins][widget][flow]")
{
    auto engine = loadEngine();
    RackScreen s(*engine);
    REQUIRE(s.rack.runAction("view:plugins:ch1:0") == "ok");
    REQUIRE(s.rack.pluginsView()->pickTarget().has_value());
    CHECK(s.rack.pluginsView()->pickTarget()->gap == 0);
    s.rack.runAction("plugins:select:1");
    const auto name = s.rack.pluginsView()->selectedPlugin()->ref.name;
    s.rack.runAction("plugins:pick");
    CHECK(engine->state().channels[0].slots.front().label == name); // en el hueco 0

    s.rack.runAction("plus:ch4");
    REQUIRE(s.rack.pluginsVisible());
    CHECK(s.rack.pluginsView()->pickTarget()->channel == ChannelId{4});
    s.rack.runAction("view:rack");
    CHECK_FALSE(s.rack.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsFlow: cerrar sin elegir no carga nada y la barra Plugins abre el modo explorar",
                 "[ui][plugins][widget][flow]")
{
    auto engine = loadEngine();
    RackScreen s(*engine);
    const auto before = engine->session().plugins.size();
    s.rack.runAction("plus:ch1");
    REQUIRE(s.rack.pluginsVisible());
    s.rack.pluginsView()->closeButton().onClick(); // "Rack" de la cabecera
    CHECK_FALSE(s.rack.pluginsVisible());
    CHECK(engine->session().plugins.size() == before);

    s.rack.runAction("view:plugins"); // sin destino: modo explorar
    REQUIRE(s.rack.pluginsVisible());
    CHECK_FALSE(s.rack.pluginsView()->pickTarget().has_value());
    s.rack.runAction("view:rack");
    CHECK_FALSE(s.rack.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsFlow: sin biblioteca conectada el (+) conserva el plugin de relleno",
                 "[ui][plugins][widget][flow]")
{
    auto engine = loadEngine();
    RackScreen s(*engine, {}, false);
    const auto before = engine->state().channels[1].slots.size();
    s.rack.column(1)->addZone().onClick();
    CHECK_FALSE(s.rack.pluginsVisible());
    REQUIRE(engine->state().channels[1].slots.size() == before + 1);
    CHECK(engine->state().channels[1].slots.back().label == "Plugin nuevo");
    CHECK(s.rack.runAction("view:plugins") == "ok"); // sin biblioteca no abre
    CHECK_FALSE(s.rack.pluginsVisible());
}

TEST_CASE_METHOD(JuceFixture, "PluginsFlow: los favoritos se guardan en la carpeta de datos y se recuperan",
                 "[ui][plugins][widget][flow]")
{
    const auto dir = tempDir("flow");
    PluginKey key;
    {
        auto engine = loadEngine();
        RackScreen s(*engine, dir);
        s.rack.runAction("plugins:star:3");
        key = keyOf(s.rack.pluginsView()->rowPlugin(2)->ref);
    }
    REQUIRE(fs::exists(dir / LibraryPrefs::kFileName));
    auto engine = loadEngine();
    RackScreen s(*engine, dir);
    s.rack.runAction("plugins:fav");
    REQUIRE(s.rack.pluginsView()->rowCount() == 1);
    CHECK(keyOf(s.rack.pluginsView()->rowPlugin(0)->ref) == key);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE_METHOD(
    JuceFixture,
    "PluginsFlow: las acciones de busqueda, filtros y escaneo funcionan por el mismo camino que los widgets",
    "[ui][plugins][widget][flow]")
{
    auto engine = loadEngine();
    RackScreen s(*engine);
    s.rack.runAction("plugins:search:reverb");
    const int reverbs = s.rack.pluginsView()->rowCount();
    CHECK(reverbs > 0);
    s.rack.runAction("plugins:format:CLAP");
    CHECK(s.rack.pluginsView()->rowCount() < reverbs);
    s.rack.runAction("plugins:clear");
    CHECK_FALSE(s.rack.pluginsView()->filter().active());
    CHECK(s.rack.runAction("plugins:format:XXX") == "formato desconocido");

    s.rack.runAction("plugins:scanall");
    CHECK(engine->scanner().running);
    s.rack.runAction("plugins:tick:1");
    CHECK(engine->scanner().filesDone > 0);
    s.rack.runAction("plugins:cancel");
    CHECK_FALSE(engine->scanner().running);
    s.rack.runAction("plugins:tab:failed");
    CHECK(s.rack.pluginsView()->rowCount() == 2);
}
