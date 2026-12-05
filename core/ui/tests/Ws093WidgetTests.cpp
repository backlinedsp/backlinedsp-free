// WS-093: miniaturas del catálogo en la biblioteca (una petición por tipo y ancho, petición en vuelo, `noThumbnail`
// recordado, sólo tarjetas visibles, preferencia «Miniaturas», miniatura grande de la vista previa) y «Reducir
// movimiento» (Ajustes › Apariencia, en caliente, sin transición del cajón). Sobre MockEngine, con un envoltorio de la
// biblioteca que cuenta y retiene las peticiones. Sin ventanas reales ni entrada simulada. Nombres de TEST_CASE sólo
// ASCII (ctest en Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <set>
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
};

std::unique_ptr<MockEngine> loadEngine(MockScenario scenario)
{
    EditionLimits limits = kReferenceLimits;
    limits.pluginInstances = EditionLimits::kUnlimited;
    std::unique_ptr<MockEngine> engine;
    std::string error;
    INFO(error);
    REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, scenario, limits, engine, error));
    return engine;
}

std::string keyOf(const PluginRef& ref)
{
    return std::string(toString(ref.format)) + ":" + ref.uid;
}

/// La biblioteca del MockEngine con las peticiones de miniatura a la vista: las cuenta y apunta su ancho, puede
/// retenerlas (petición en vuelo) y puede contestar «no hay miniatura» como el motor real (`plugin.noThumbnail`).
class SpyLibrary final : public IPluginLibrarySource
{
public:
    explicit SpyLibrary(MockEngine& engine) : engine_(engine)
    {
    }
    const std::vector<PluginDescription>& catalog() const override
    {
        return engine_.catalog();
    }
    const ScannerState& scanner() const override
    {
        return engine_.scanner();
    }
    std::vector<BlacklistEntry> blacklist() const override
    {
        return engine_.blacklist();
    }
    CommandResult startScan(bool rescanAll) override
    {
        return engine_.startScan(rescanAll);
    }
    CommandResult cancelScan() override
    {
        return engine_.cancelScan();
    }
    CommandResult unblacklist(const std::string& path) override
    {
        return engine_.unblacklist(path);
    }
    CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) override
    {
        return engine_.addPlugin(channel, plugin, gapIndex);
    }
    void setLibraryListener(std::function<void()> listener) override
    {
        listener_ = listener;
        engine_.setLibraryListener(std::move(listener));
    }
    std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const override
    {
        return engine_.catalogThumbnailRevision(plugin);
    }
    CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth) override
    {
        sent.push_back({plugin, maxWidth});
        ++perType[keyOf(plugin)];
        if (hold)
        {
            pending.push_back({plugin, maxWidth});
            return CommandResult::Ok;
        }
        if (answerNone)
        {
            auto payload = std::make_shared<ThumbnailPayload>();
            payload->none = true;
            payload->maxWidth = maxWidth;
            none_[keyOf(plugin)] = std::move(payload);
            if (listener_)
                listener_();
            return CommandResult::Ok;
        }
        return engine_.requestCatalogThumbnail(plugin, maxWidth);
    }
    std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const override
    {
        if (const auto it = none_.find(keyOf(plugin)); it != none_.end())
            return it->second;
        return engine_.catalogThumbnail(plugin);
    }
    /// Entrega las peticiones retenidas (la respuesta del motor llega ahora).
    void release()
    {
        auto batch = std::move(pending);
        pending.clear();
        hold = false;
        for (const auto& [ref, width] : batch)
            engine_.requestCatalogThumbnail(ref, width);
    }

    bool hold = false;
    bool answerNone = false;
    std::vector<std::pair<PluginRef, int>> sent;
    std::vector<std::pair<PluginRef, int>> pending;
    std::map<std::string, int> perType;

private:
    MockEngine& engine_;
    std::function<void()> listener_;
    std::map<std::string, std::shared_ptr<const ThumbnailPayload>> none_;
};

/// La biblioteca sola con el tamaño de un cajón, sobre el envoltorio.
struct Drawer
{
    Drawer() : engine(loadEngine(MockScenario::FixtureOnly)), spy(*engine), view(*engine, spy, prefs)
    {
        view.setStyle(Theme(ThemeMode::Dark), Density::Normal);
        view.setSize(480, 640);
        spy.setLibraryListener([this] { view.refresh(); });
        view.refresh();
    }
    ~Drawer()
    {
        spy.setLibraryListener({});
    }
    std::unique_ptr<MockEngine> engine;
    SpyLibrary spy;
    LibraryPrefs prefs;
    PluginLibraryView view;
};

AppShellOptions shellOptions()
{
    AppShellOptions o;
    o.animate = false;
    o.autoRefresh = false;
    return o;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws093 widget: several visible cards of one type ask the engine once per width",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    REQUIRE(s.view.rowCount() >= 3);
    const auto ref0 = s.view.rowPlugin(0)->ref;
    const auto ref1 = s.view.rowPlugin(1)->ref;
    s.engine->setCatalogThumbnail(ref0, true);
    s.engine->setCatalogThumbnail(ref1, true);
    CHECK(s.spy.perType[keyOf(ref0)] == 1);
    CHECK(s.spy.perType[keyOf(ref1)] == 1);
    CHECK(s.spy.sent.size() == 2);
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid());
    CHECK(s.view.cardAt(1)->model().thumbnail.isValid());
    // Repintar, refrescar y desplazarse no repiten nada.
    for (int i = 0; i < 4; ++i)
    {
        s.view.refresh();
        s.view.scrollListTo(s.view.rowCount() - 1);
        s.view.scrollListTo(0);
    }
    CHECK(s.spy.sent.size() == 2);
    CHECK(s.spy.sent[0].second == s.spy.sent[1].second); // el mismo ancho para todas las tarjetas
    CHECK(s.spy.sent[0].second >= 32);
    CHECK(s.spy.sent[0].second <= 1280);
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: a request still in flight is not repeated and the image arrives later",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    s.spy.hold = true;
    const auto ref = s.view.rowPlugin(0)->ref;
    s.engine->setCatalogThumbnail(ref, true);
    REQUIRE(s.spy.sent.size() == 1);
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid()); // mientras tanto, el glifo
    for (int i = 0; i < 5; ++i)
    {
        s.view.refresh();
        s.view.scrollListTo(s.view.rowCount() - 1);
        s.view.scrollListTo(0);
        s.view.setShowThumbnails(false);
        s.view.setShowThumbnails(true);
    }
    CHECK(s.spy.sent.size() == 1);
    s.spy.release(); // llega la respuesta del motor
    CHECK(s.spy.sent.size() == 1);
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: a noThumbnail answer is remembered and the card keeps the glyph",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    s.spy.answerNone = true;
    const auto ref = s.view.rowPlugin(0)->ref;
    s.engine->setCatalogThumbnail(ref, true);
    REQUIRE(s.spy.sent.size() == 1);
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid());
    for (int i = 0; i < 4; ++i)
    {
        s.view.refresh();
        s.view.scrollListTo(s.view.rowCount() - 1);
        s.view.scrollListTo(0);
    }
    CHECK(s.spy.sent.size() == 1);
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid());
    CHECK_FALSE(s.view.cardAt(0)->layout().thumbnail);
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: only the visible cards ask for their thumbnail while scrolling",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    const int rows = s.view.rowCount();
    REQUIRE(rows >= 8);
    for (int i = 0; i < rows; ++i)
        s.engine->setCatalogThumbnail(s.view.rowPlugin(i)->ref, true);
    const auto first = s.spy.sent.size();
    CHECK(first >= 1);
    CHECK(static_cast<int>(first) < rows); // la lista es virtual: no se piden las que no se ven
    CHECK(s.spy.perType[keyOf(s.view.rowPlugin(rows - 1)->ref)] == 0);

    s.view.scrollListTo(rows - 1);
    CHECK(s.spy.sent.size() > first);
    CHECK(s.spy.perType[keyOf(s.view.rowPlugin(rows - 1)->ref)] == 1);
    for (const auto& entry : s.spy.perType)
        CHECK(entry.second == 1); // nunca dos veces por tipo y ancho
    const auto afterScroll = s.spy.sent.size();
    s.view.scrollListTo(0); // volver no repite lo ya pedido
    CHECK(s.spy.sent.size() == afterScroll);
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: with the Thumbnails preference off nothing is requested, preview included",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    s.view.setShowThumbnails(false);
    const auto ref = s.view.rowPlugin(0)->ref;
    s.engine->setCatalogThumbnail(ref, true);
    s.view.selectRow(0);
    s.view.refresh();
    CHECK(s.spy.sent.empty());
    CHECK_FALSE(s.view.cardAt(0)->model().thumbnail.isValid());
    CHECK(s.view.previewThumbnailBounds().isEmpty());
    s.view.setShowThumbnails(true); // al activarla se piden las visibles (tarjeta y vista previa)
    CHECK_FALSE(s.spy.sent.empty());
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: the inline preview asks for one wider image from the same cache",
                 "[ws093][widget][thumbnail]")
{
    Drawer s;
    const auto ref = s.view.rowPlugin(0)->ref;
    s.engine->setCatalogThumbnail(ref, true);
    REQUIRE(s.spy.sent.size() == 1);
    const int cardWidth = s.spy.sent[0].second;
    CHECK(s.view.previewThumbnailBounds().isEmpty()); // sin selección no hay vista previa

    s.view.selectRow(0);
    REQUIRE(s.spy.sent.size() == 2);
    CHECK(s.spy.sent[1].second > cardWidth); // otra anchura, bajo demanda
    CHECK(s.spy.sent[1].second <= 640);
    CHECK_FALSE(s.view.previewThumbnailBounds().isEmpty());
    CHECK(s.view.previewBounds().contains(s.view.previewThumbnailBounds()));
    CHECK(s.view.cardAt(0)->model().thumbnail.isValid()); // la tarjeta sigue con su imagen
    for (int i = 0; i < 3; ++i)
        s.view.refresh();
    CHECK(s.spy.sent.size() == 2);

    s.view.selectRow(-1); // al cerrar la vista previa, la miniatura grande desaparece
    CHECK(s.view.previewThumbnailBounds().isEmpty());
    s.view.selectRow(0); // y al reabrirla no se vuelve a pedir
    CHECK(s.spy.sent.size() == 2);
    CHECK_FALSE(s.view.previewThumbnailBounds().isEmpty());
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: Reduce motion opens the drawer without a transition",
                 "[ws093][widget][motion]")
{
    for (const bool reduce : {false, true})
    {
        auto engine = loadEngine(MockScenario::Demo);
        RackView view(*engine, {Density::Normal, ThemeMode::Dark, true});
        view.setPluginLibrary(engine.get(), {});
        view.setSize(1366, 768);
        view.setReduceMotion(reduce);
        view.showPlugins(true);
        REQUIRE(view.pluginsView() != nullptr);
        auto& animator = juce::Desktop::getInstance().getAnimator();
        if (reduce)
        {
            CHECK_FALSE(animator.isAnimating(view.pluginsView()));
            CHECK(view.pluginsView()->getBounds() == view.drawerBounds()); // abre de golpe
        }
        else
        {
            CHECK(animator.isAnimating(view.pluginsView())); // desliza desde la derecha
            CHECK(view.pluginsView()->getX() >= view.drawerBounds().getRight());
        }
        animator.cancelAllAnimations(true);
        view.showPlugins(false);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws093 widget: the Appearance switch applies live, is reported for saving and follows SHOW",
                 "[ws093][widget][settings]")
{
    auto engine = loadEngine(MockScenario::Demo);
    AppShell shell(*engine, shellOptions());
    shell.setSize(1280, 760);
    std::vector<Appearance> chosen;
    shell.onAppearanceChanged = [&](Appearance a) { chosen.push_back(a); };
    shell.refresh(1000);
    shell.openSettings(SettingsSection::Appearance);
    auto& settings = shell.settings();
    REQUIRE(settings.reduceMotionButton(true) != nullptr);
    REQUIRE(settings.reduceMotionButton(false) != nullptr);
    CHECK(settings.reduceMotionButton(false)->isSelected()); // apagado por defecto
    CHECK_FALSE(settings.reduceMotionButton(true)->isSelected());
    CHECK_FALSE(shell.rack().reduceMotion());
    CHECK_FALSE(shell.appearance().reduceMotion);

    settings.reduceMotionButton(true)->onClick();
    CHECK(shell.rack().reduceMotion()); // en caliente, sin reiniciar
    CHECK(shell.appearance().reduceMotion);
    REQUIRE(chosen.size() == 1);
    CHECK(chosen.back().reduceMotion);
    shell.refresh(1100);
    CHECK(settings.reduceMotionButton(true)->isSelected());
    CHECK_FALSE(settings.reduceMotionButton(false)->isSelected());

    // Cambiar otra opción conserva el ajuste.
    settings.densityButton(Density::Touch)->onClick();
    CHECK(chosen.back().reduceMotion);
    CHECK(shell.rack().reduceMotion());

    shell.refresh(1150);
    settings.reduceMotionButton(false)->onClick();
    CHECK_FALSE(shell.rack().reduceMotion());
    CHECK_FALSE(chosen.back().reduceMotion);

    // En SHOW los ajustes son de sólo lectura.
    REQUIRE(engine->setShowMode(true) == CommandResult::Ok);
    shell.refresh(1200);
    shell.openSettings(SettingsSection::Appearance);
    shell.refresh(1300);
    const auto before = chosen.size();
    settings.reduceMotionButton(true)->onClick();
    CHECK(chosen.size() == before);
    CHECK_FALSE(shell.rack().reduceMotion());
}

TEST_CASE_METHOD(JuceFixture, "ws093 widget: the Reduce motion buttons keep the touch target of their density",
                 "[ws093][widget][settings][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        auto engine = loadEngine(MockScenario::Demo);
        auto options = shellOptions();
        options.density = density;
        AppShell shell(*engine, options);
        shell.setSize(1280, 800);
        shell.refresh(1000);
        shell.openSettings(SettingsSection::Appearance);
        shell.refresh(1100);
        for (const bool value : {false, true})
        {
            auto* button = shell.settings().reduceMotionButton(value);
            REQUIRE(button != nullptr);
            CHECK(button->getHeight() >= minTouchTarget(density));
        }
    }
}
