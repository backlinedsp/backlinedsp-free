// WS-073: tarjeta de plugin, mini-panel y zona de tarjetas sobre datos reales (MockEngine), sin ventanas en el
// escritorio, sin dispositivos y sin entrada simulada del sistema: los gestos se prueban construyendo eventos de ratón
// que se pasan directamente a los componentes. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/CardZone.h"
#include "backlinedsp/ui/MiniPanelView.h"
#include "backlinedsp/ui/PluginCardView.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/rack/KeyParamsLogic.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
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

juce::MouseEvent mouseAt(juce::Component& c, float x, bool dragged = false, int clicks = 1)
{
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {x, 5.0f}, juce::ModifierKeys(), 0.0f,
                            0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), {x, 5.0f},
                            juce::Time::getCurrentTime(), clicks, dragged);
}

/// Una zona de tarjetas sobre el canal con `plugins` slots del motor simulado.
struct Rig
{
    std::unique_ptr<MockEngine> engine = demoEngine();
    CardZone zone;
    ChannelId channel;
    std::vector<PluginId> opened;     // pantallas de plugin pedidas
    std::vector<PluginId> chainFocus; // «+N» -> vista Cadena
    LibraryPrefs library;
    UiPrefs ui;

    explicit Rig(int plugins = 3, Density density = Density::Normal, int clientHeight = 1002, int cardWidth = 300,
                 bool dark = true)
        : zone(*engine)
    {
        for (const auto& c : engine->state().channels)
            if (c.bus == false && c.active)
            {
                channel = c.id;
                break;
            }
        REQUIRE(channel.value != 0);
        while (static_cast<int>(slots().size()) < plugins)
            REQUIRE(engine->addPlugin(channel, "Plugin de prueba " + std::to_string(slots().size() + 1)) ==
                    CommandResult::Ok);
        zone.setStyle(dark ? ThemeMode::Dark : ThemeMode::Light, density, TextScale::Normal);
        zone.setPrefs(&library, &ui);
        zone.onOpenScreen = [this](PluginId id) { opened.push_back(id); };
        zone.onOpenChain = [this](ChannelId, PluginId id) { chainFocus.push_back(id); };
        engine->setListener([this](const RackChange& change) { zone.handleChange(change); });
        zone.setChannel(channel);
        zone.setWindowContext(clientHeight, cardWidth);
        const auto size = zone.zoneSize();
        zone.setBounds(0, 0, size.x, size.y);
    }
    ~Rig()
    {
        engine->setListener({});
    }
    const std::vector<SlotView>& slots() const
    {
        for (const auto& c : engine->state().channels)
            if (c.id == channel)
                return c.slots;
        static const std::vector<SlotView> none;
        return none;
    }
};

/// Índice de la primera barra continua del panel (las de interruptor o lista no se arrastran).
int firstContinuous(MiniPanelView& panel)
{
    for (int i = 0; i < panel.paramCount(); ++i)
        if (panel.bar(i).param().kind == ParamKind::Continuous)
            return i;
    return -1;
}

ThumbnailPayload rgba(std::uint64_t revision, int w, int h, std::uint8_t value = 200)
{
    ThumbnailPayload p;
    p.revision = revision;
    p.width = w;
    p.height = h;
    p.mime = ThumbnailPayload::kMimeRgba;
    p.bytes.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4U, value);
    for (std::size_t i = 3; i < p.bytes.size(); i += 4)
        p.bytes[i] = 255; // opaco
    return p;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws073 cache: decodes once per revision, evicts by memory and tolerates broken images",
                 "[ws073][widgets][thumbnail]")
{
    ThumbnailCache cache(2 * 64 * 48 * 4 + 16); // caben dos imágenes de 64 x 48
    const auto a = std::make_shared<ThumbnailPayload>(rgba(1, 64, 48, 10));
    const auto image = cache.imageFor(PluginId{1}, a);
    REQUIRE(image.isValid());
    CHECK(image.getWidth() == 64);
    CHECK(image.getHeight() == 48);
    CHECK(image.getPixelAt(3, 3).getRed() == 10);
    CHECK(cache.decodeCount() == 1);
    (void)cache.imageFor(PluginId{1}, a); // repintar no decodifica
    (void)cache.imageFor(PluginId{1}, a);
    CHECK(cache.decodeCount() == 1);

    const auto next = std::make_shared<ThumbnailPayload>(rgba(2, 64, 48, 99));
    CHECK(cache.imageFor(PluginId{1}, next).getPixelAt(0, 0).getRed() == 99);
    CHECK(cache.decodeCount() == 2);
    CHECK(cache.bytes() == 64U * 48U * 4U);

    (void)cache.imageFor(PluginId{2}, std::make_shared<ThumbnailPayload>(rgba(1, 64, 48)));
    (void)cache.imageFor(PluginId{3}, std::make_shared<ThumbnailPayload>(rgba(1, 64, 48)));
    CHECK(cache.count() == 2); // cayó la menos usada
    CHECK_FALSE(cache.cached(PluginId{1}).isValid());
    CHECK(cache.cached(PluginId{3}).isValid()); // la que se está pidiendo nunca cae
    CHECK(cache.bytes() <= 2U * 64U * 48U * 4U + 16U);

    auto none = std::make_shared<ThumbnailPayload>();
    none->none = true;
    CHECK_FALSE(cache.imageFor(PluginId{4}, none).isValid());
    auto broken = std::make_shared<ThumbnailPayload>(rgba(9, 64, 48));
    broken->bytes.resize(10); // RGBA incompleto
    CHECK_FALSE(cache.imageFor(PluginId{5}, broken).isValid());
    auto garbage = std::make_shared<ThumbnailPayload>();
    garbage->revision = 3;
    garbage->width = 10;
    garbage->height = 10;
    garbage->mime = "image/jpeg";
    garbage->bytes = {1, 2, 3, 4};
    CHECK_FALSE(cache.imageFor(PluginId{6}, garbage).isValid());
    CHECK_FALSE(cache.imageFor(PluginId{7}, nullptr).isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws073 card: the model comes from the real slot and bypass goes to the engine",
                 "[ws073][widgets][card]")
{
    Rig rig(3);
    const SlotView slot = rig.slots().front(); // copia: el estado del motor se reemplaza en cada cambio
    REQUIRE(rig.zone.cardFor(slot.id) != nullptr);
    auto& card = *rig.zone.cardFor(slot.id);
    CHECK(card.model().name == (slot.label.empty() ? "?" : slot.label));
    CHECK(card.model().format == slot.format);
    CHECK(card.model().state == CardState::Active);
    CHECK(card.model().latencyMs >= 0.0);
    CHECK(card.preferredHeight() == card.metrics().cardFull);

    card.onBypass(true); // el botón B
    CHECK(rig.slots().front().bypass);
    CHECK(rig.zone.cardFor(slot.id)->model().state == CardState::Bypass);
    card.onBypass(false);
    CHECK_FALSE(rig.slots().front().bypass);

    // Los estados vienen de la instancia, y no mueven la disposición.
    const auto before = rig.zone.stripLayout().visible;
    rig.engine->setSlotInstance(slot.id, SlotInstance::LoadFailed);
    CHECK(rig.zone.cardFor(slot.id)->model().state == CardState::Failed);
    CHECK(rig.zone.cardFor(slot.id)->model().reason == "No se pudo cargar");
    rig.engine->setSlotInstance(slot.id, SlotInstance::Loading);
    CHECK(rig.zone.cardFor(slot.id)->model().state == CardState::Loading);
    rig.engine->setSlotInstance(slot.id, SlotInstance::Ready);
    CHECK(rig.zone.stripLayout().visible == before);
    CHECK(rig.zone.stripLayout().form == CardForm::Full);

    rig.engine->setNonFiniteBlocks(slot.id, 1); // el contador sube: salida silenciada
    CHECK(rig.zone.cardFor(slot.id)->model().state == CardState::Sanitized);
}

TEST_CASE_METHOD(JuceFixture, "ws073 card: touch targets are at least ctl high in Normal and Touch",
                 "[ws073][widgets][card][touch]")
{
    for (const auto density : {Density::Normal, Density::Touch})
    {
        Rig rig(3, density, density == Density::Touch ? 1002 : 1002, 414);
        REQUIRE_FALSE(rig.zone.visibleParts().empty());
        for (auto* part : rig.zone.visibleParts())
        {
            CHECK(part->getHeight() >= part->minTouchSide());
            if (auto* card = dynamic_cast<PluginCard*>(part))
            {
                const auto l = card->layout();
                CHECK(l.bypass.getWidth() >= card->minTouchSide());
                CHECK(l.bypass.getHeight() >= card->minTouchSide());
                if (l.eyeVisible) // WS-180 (b): ya no hay «...»; el ojo es el otro objetivo
                {
                    CHECK(l.eye.getWidth() >= card->minTouchSide());
                    CHECK(l.eye.getHeight() >= card->minTouchSide());
                }
            }
        }
        CHECK(rig.zone.visibleParts().front()->minTouchSide() == (density == Density::Touch ? 56 : 44));
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws073 zone: a tap opens the mini-panel with the key parameters, a second tap or Esc closes it",
                 "[ws073][widgets][panel]")
{
    Rig rig(4);
    CHECK(rig.zone.panel() == nullptr);
    const auto id = rig.slots()[1].id;
    rig.zone.activateCard(id);
    REQUIRE(rig.zone.openPlugin().has_value());
    CHECK(*rig.zone.openPlugin() == id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    const auto& layout = rig.zone.stripLayout();
    CHECK(layout.panelParams >= 2);
    CHECK(panel->paramCount() == layout.panelParams);
    CHECK(panel->getHeight() == layout.panelHeight);
    CHECK(panel->getHeight() == MiniPanel::heightFor(layout.panelParams, layout.panelColumns, panel->metrics()));
    CHECK(MiniPanel::columnsFor(panel->getWidth(), panel->metrics()) == layout.panelColumns);
    CHECK(rig.zone.cardFor(id)->isOpen());
    CHECK(panel->getY() == rig.zone.cardFor(id)->getBottom());
    CHECK(layout.usedHeight <= layout.cardZone);
    for (auto* part : rig.zone.visibleParts())
        CHECK(part->getBottom() <= rig.zone.getHeight()); // sin scroll: todo cabe

    // Otra tarjeta: el panel se muda (uno por tira).
    const auto other = rig.slots()[2].id;
    rig.zone.activateCard(other);
    CHECK(*rig.zone.openPlugin() == other);
    CHECK_FALSE(rig.zone.cardFor(id)->isOpen());
    CHECK(rig.zone.cardFor(other)->isOpen());

    CHECK(rig.zone.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    CHECK_FALSE(rig.zone.openPlugin().has_value());
    CHECK(rig.zone.panel() == nullptr);
    CHECK_FALSE(rig.zone.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));

    rig.zone.activateCard(id);
    rig.zone.activateCard(id);
    CHECK_FALSE(rig.zone.openPlugin().has_value());
    CHECK(rig.opened.empty()); // abrir y cerrar el panel no abre ninguna pantalla
}

TEST_CASE_METHOD(JuceFixture, "ws073 panel: param.set from the mini-panel changes the engine state and text",
                 "[ws073][widgets][panel][params]")
{
    Rig rig(3);
    const auto id = rig.slots().front().id;
    rig.zone.activateCard(id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->paramCount() >= 2);
    const auto param = panel->shownIds().front();
    const auto find = [&]
    {
        const auto detail = rig.engine->pluginDetail(id);
        return *std::find_if(detail.params.begin(), detail.params.end(),
                             [&](const ParamView& p) { return p.id == param; });
    };
    const float before = find().value;
    const float target = before > 0.5f ? 0.1f : 0.9f;
    panel->bar(0).onNormChanged(target); // un toque o una tecla: sale al momento
    CHECK(find().value == target);
    CHECK(panel->sentCount() == 1);
    // La barra enseña el texto nuevo del motor tras el aviso de parámetros.
    CHECK(panel->bar(0).param().norm == target);
    CHECK(panel->bar(0).param().valueText == find().text);
    CHECK_FALSE(panel->bar(0).param().valueText.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws073 panel: a drag opens a gesture, coalesces the values and ends with the last one",
                 "[ws073][widgets][panel][params]")
{
    Rig rig(3);
    const auto id = rig.slots().front().id;
    rig.zone.activateCard(id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    const int index = firstContinuous(*panel);
    REQUIRE(index >= 0);
    auto& bar = panel->bar(index);
    const auto address = ParamAddress{id, panel->shownIds()[static_cast<std::size_t>(index)]};
    REQUIRE(bar.getWidth() > 100);

    bar.mouseDown(mouseAt(bar, 70.0f));
    REQUIRE(bar.dragging());
    REQUIRE(rig.engine->openGestures().size() == 1);
    CHECK(rig.engine->openGestures().front().param == address.param);
    const float start = bar.param().norm;
    const float direction = start > 0.5f ? -1.0f : 1.0f;
    for (int i = 1; i <= 25; ++i)
        bar.mouseDrag(mouseAt(bar, 70.0f + direction * static_cast<float>(i) * 2.0f, true));
    CHECK(panel->sentCount() == 0); // todo coalescido: nada sale hasta el siguiente tic o hasta soltar
    CHECK(bar.param().norm != start);
    const float last = bar.param().norm;
    bar.mouseUp(mouseAt(bar, 20.0f, true));
    CHECK(panel->sentCount() == 1); // el último valor, una sola vez
    CHECK(rig.engine->openGestures().empty());
    const auto detail = rig.engine->pluginDetail(id);
    const auto it = std::find_if(detail.params.begin(), detail.params.end(),
                                 [&](const ParamView& p) { return p.id == address.param; });
    REQUIRE(it != detail.params.end());
    CHECK(it->value == last);

    // Con el eco del motor en camino, una barra que se arrastra no se pisa.
    bar.mouseDown(mouseAt(bar, 70.0f));
    bar.mouseDrag(mouseAt(bar, 70.0f + (last > 0.5f ? -20.0f : 20.0f), true));
    const float dragged = bar.param().norm;
    panel->refresh();
    CHECK(bar.param().norm == dragged);
    bar.mouseUp(mouseAt(bar, 30.0f, true));
}

TEST_CASE_METHOD(JuceFixture, "ws073 panel: a double tap restores the default value", "[ws073][widgets][panel][params]")
{
    Rig rig(3);
    const auto id = rig.slots().front().id;
    rig.zone.activateCard(id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    const int index = firstContinuous(*panel);
    REQUIRE(index >= 0);
    auto& bar = panel->bar(index);
    const float def = bar.param().defaultNorm;
    bar.onNormChanged(def > 0.5f ? 0.1f : 0.95f);
    REQUIRE(bar.param().norm != def);
    bar.mouseDoubleClick(mouseAt(bar, 10.0f, false, 2));
    const auto detail = rig.engine->pluginDetail(id);
    const auto param = panel->shownIds()[static_cast<std::size_t>(index)];
    const auto it =
        std::find_if(detail.params.begin(), detail.params.end(), [&](const ParamView& p) { return p.id == param; });
    REQUIRE(it != detail.params.end());
    CHECK(it->value == def);
}

TEST_CASE_METHOD(JuceFixture, "ws073 panel: SHOW keeps the mini-panel operative", "[ws073][widgets][panel][show]")
{
    Rig rig(3);
    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    const auto id = rig.slots().front().id;
    rig.zone.activateCard(id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    const auto param = panel->shownIds().front();
    const auto value = [&]
    {
        const auto detail = rig.engine->pluginDetail(id);
        return std::find_if(detail.params.begin(), detail.params.end(),
                            [&](const ParamView& p) { return p.id == param; })
            ->value;
    };
    const float target = value() > 0.5f ? 0.2f : 0.8f;
    panel->bar(0).onNormChanged(target);
    CHECK(value() == target);
    CHECK_FALSE(rig.zone.stripLayout().addTarget);
}

TEST_CASE_METHOD(JuceFixture, "ws073 zone: with fewer than two key parameters the tap opens the plugin screen",
                 "[ws073][widgets][panel]")
{
    Rig rig(3);
    const SlotView slot = rig.slots().front(); // copia: el estado del motor se reemplaza en cada cambio
    const auto key = keyOfSlot(slot);
    REQUIRE(key.has_value());
    // Perfil del usuario con una sola clave: ni 2 parámetros, ni mini-panel.
    const auto params = rig.engine->pluginDetail(slot.id).params;
    LibraryPrefs prefs;
    while (KeyParamsProfile::resolve(prefs, *key, params).size() > 1)
        REQUIRE(KeyParamsProfile::toggle(prefs, *key, params, KeyParamsProfile::resolve(prefs, *key, params).back())
                    .changed);
    REQUIRE(KeyParamsProfile::resolve(prefs, *key, params).size() == 1);
    rig.zone.setPrefs(&prefs, &rig.ui);
    rig.zone.activateCard(slot.id);
    CHECK_FALSE(rig.zone.openPlugin().has_value());
    REQUIRE(rig.opened.size() == 1);
    CHECK(rig.opened.front() == slot.id);
    // Otro plugin de la misma tira conserva su panel.
    rig.zone.activateCard(rig.slots()[1].id);
    CHECK(rig.zone.openPlugin().has_value());
}

TEST_CASE_METHOD(JuceFixture,
                 "ws073 zone: overflow shows compact cards, +N, pinned ones and opens the Chain also with SHOW",
                 "[ws073][widgets][more]")
{
    Rig rig(9, Density::Normal, 690, 300); // Z = 273: 5 compactas -> 4 visibles y «+N»
    const auto& layout = rig.zone.stripLayout();
    CHECK(layout.form == CardForm::Compact);
    CHECK(layout.visible.size() == 4);
    CHECK(layout.hidden == 5);
    REQUIRE(rig.zone.moreCard() != nullptr);
    CHECK(rig.zone.moreCard()->summary().hidden == 5);
    CHECK(rig.zone.moreCard()->summary().positions.front() == 5);
    CHECK(rig.zone.cardFor(rig.slots()[0].id)->model().position == 1); // con ocultas, cada tarjeta lleva su posición
    CHECK(rig.zone.moreCard()->getBottom() <= rig.zone.getHeight());

    rig.zone.moreCard()->onActivate();
    REQUIRE(rig.chainFocus.size() == 1);
    CHECK(rig.chainFocus.front() == rig.slots()[4].id); // Cadena con el foco en el primer oculto
    CHECK(rig.opened.empty());

    REQUIRE(rig.engine->setShowMode(true) == CommandResult::Ok);
    REQUIRE(rig.zone.moreCard() != nullptr);
    rig.zone.moreCard()->onActivate();
    // WS-114 (b), enmienda a ADR-0010 decisión 8: con SHOW, «+N» abre también la Cadena (en sólo lectura)
    REQUIRE(rig.chainFocus.size() == 2);
    CHECK(rig.chainFocus.back() == rig.slots()[4].id);
    CHECK(rig.opened.empty());
    CHECK(rig.zone.moreCard()->summary().showMode);
    REQUIRE(rig.engine->setShowMode(false) == CommandResult::Ok);

    // Un fijado que estaba oculto pasa a verse.
    const auto last = rig.slots().back().id;
    CHECK(rig.zone.cardFor(last) == nullptr);
    REQUIRE(rig.ui.setPinned(rig.engine->state().sessionId, last, true));
    rig.zone.refresh();
    REQUIRE(rig.zone.cardFor(last) != nullptr);
    CHECK(rig.zone.cardFor(last)->isVisible());
    CHECK(rig.zone.cardFor(last)->model().pinned);
    CHECK(rig.zone.stripLayout().visible.size() == 4);
    CHECK(rig.zone.stripLayout().visible.back() == static_cast<int>(rig.slots().size()) - 1);

    // Oculto: bypass y fallo cuentan en la tarjeta «+N».
    const auto hidden = rig.slots()[5].id;
    REQUIRE(rig.engine->setBypass(hidden, true) == CommandResult::Ok);
    rig.engine->setSlotInstance(rig.slots()[6].id, SlotInstance::LoadFailed);
    CHECK(rig.zone.moreCard()->summary().bypassed == 1);
    CHECK(rig.zone.moreCard()->summary().failed == 1);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws073 thumbnails: the Rack card neither asks for nor decodes the image any more, it keeps the sketch",
                 "[ws073][widgets][thumbnail]")
{
    // WS-210: el módulo del Rack pinta el dibujo de trazo (WS-180 b) y la imagen no la ve nadie en la tira: ya no se
    // pide ni se decodifica (antes: 1 petición y 1 decodificación por revisión). Se pide en la Cadena, con su botón.
    Rig rig(3);
    const auto id = rig.slots().front().id;
    CHECK(rig.engine->thumbnailRequestCount() == 0); // sin miniatura publicada no se pide nada
    CHECK_FALSE(rig.zone.cardFor(id)->model().thumbnail.isValid());

    rig.engine->setThumbnail(id, true);
    CHECK(rig.engine->thumbnailRequestCount() == 0);                // antes 1
    CHECK_FALSE(rig.zone.cardFor(id)->model().thumbnail.isValid()); // antes: válida
    CHECK_FALSE(rig.zone.cardFor(id)->layout().sketch.isEmpty());
    CHECK(rig.zone.thumbnails().decodeCount() == 0); // antes 1

    rig.zone.refresh(); // reconstruir tampoco pide ni decodifica
    rig.engine->setBypass(id, true);
    CHECK(rig.engine->thumbnailRequestCount() == 0); // antes 1
    CHECK(rig.zone.thumbnails().decodeCount() == 0);

    rig.engine->setThumbnail(id, true);              // el motor recapturó: otra revisión
    CHECK(rig.engine->thumbnailRequestCount() == 0); // antes 2
    CHECK(rig.zone.thumbnails().decodeCount() == 0); // antes 2

    rig.engine->setThumbnail(id, false);
    CHECK_FALSE(rig.zone.cardFor(id)->model().thumbnail.isValid());
}

TEST_CASE_METHOD(
    JuceFixture,
    "ws073 thumbnails: with the preference Miniaturas de los plugins at No or at Si the Rack card asks nothing",
    "[ws073][widgets][thumbnail][prefs]")
{
    Rig rig(3);
    const auto id = rig.slots().front().id;
    rig.zone.setShowThumbnails(false);
    rig.engine->setThumbnail(id, true);
    CHECK(rig.engine->thumbnailRequestCount() == 0);
    CHECK_FALSE(rig.zone.cardFor(id)->model().thumbnail.isValid());

    rig.zone.setShowThumbnails(true); // antes: al volver a Sí se pedía lo publicado (1 petición, imagen válida)
    CHECK(rig.engine->thumbnailRequestCount() == 0);
    CHECK_FALSE(rig.zone.cardFor(id)->model().thumbnail.isValid());

    // Compacta: sin miniatura (la forma de una línea no la lleva).
    Rig narrow(3, Density::Normal, 690, 300);
    CHECK(narrow.zone.stripLayout().form == CardForm::Full);
}

TEST_CASE_METHOD(JuceFixture, "ws073 settings: Miniaturas de los plugins is saved and applied at once",
                 "[ws073][widgets][settings][prefs]")
{
    auto engine = demoEngine();
    AppShellOptions options;
    options.animate = false;
    options.autoRefresh = false;
    AppShell shell(*engine, options);
    shell.setSize(1280, 900);
    std::vector<Appearance> chosen;
    shell.onAppearanceChanged = [&](Appearance a) { chosen.push_back(a); };
    shell.refresh(1000);
    shell.openSettings(SettingsSection::Appearance);
    auto& settings = shell.settings();
    REQUIRE(settings.thumbnailsButton(true) != nullptr);
    REQUIRE(settings.thumbnailsButton(false) != nullptr);
    CHECK(settings.thumbnailsButton(true)->isSelected()); // por defecto, Sí
    CHECK(shell.appearance().showThumbnails);
    CHECK(settings.thumbnailsButton(false)->getHeight() >= 44);

    settings.thumbnailsButton(false)->onClick();
    CHECK_FALSE(shell.appearance().showThumbnails);
    REQUIRE(chosen.size() == 1);
    CHECK_FALSE(chosen.back().showThumbnails);
    shell.refresh(1200);
    CHECK(settings.thumbnailsButton(false)->isSelected());
    CHECK_FALSE(settings.thumbnailsButton(true)->isSelected());
    // Cambiar la densidad conserva la preferencia.
    settings.densityButton(Density::Touch)->onClick();
    CHECK_FALSE(chosen.back().showThumbnails);
}

TEST_CASE_METHOD(JuceFixture, "ws073 card: the header geometry agrees with layoutStrip for every width",
                 "[ws073][widgets][card][layout]")
{
    for (const auto density : {Density::Compact, Density::Normal, Density::Touch})
    {
        PluginCard card;
        card.setStyle(ThemeMode::Dark, density, TextScale::Normal);
        card.setForm(CardForm::Full);
        PluginCardModel model;
        model.name = "EQ de voz principal";
        model.format = "VST3";
        model.thumbnail = juce::Image(juce::Image::ARGB, 128, 96, true);
        card.setModel(model);
        const auto& m = card.metrics();
        for (int width = 140; width <= 520; ++width)
        {
            card.setSize(width, m.cardFull);
            const auto fit = cardHeaderFit(m, width);
            const auto layout = card.layout();
            INFO(densityName(density) << " " << width);
            // WS-180 (b): el módulo no lleva «...» ni miniatura del editor, y la lógica pura lo sabe
            CHECK_FALSE(fit.more);
            CHECK_FALSE(fit.thumbnail);
            CHECK(card.getNumChildComponents() == 2);
            CHECK(layout.text.getWidth() >= 0);
        }
    }
}

// WS-180 (b), H3: sin el «⋯» de la tarjeta, el «Más» del mini-panel abre el menú COMPLETO de la tira (el que sale con
// la pulsación larga), no el reducido.
TEST_CASE_METHOD(JuceFixture, "ws180b zone: the more button of the mini-panel opens the full slot menu of the strip",
                 "[ws073][ws180][ws180b][widgets][panel]")
{
    Rig rig(3);
    const auto id = rig.slots().front().id;
    std::vector<PluginId> menus;
    juce::Component* target = nullptr;
    rig.zone.onMenu = [&](PluginId plugin, juce::Component* from)
    {
        menus.push_back(plugin);
        target = from;
    };
    rig.zone.setOpenPlugin(id);
    auto* panel = rig.zone.panel();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->isVisible());
    REQUIRE(panel->onMore);
    panel->onMore();
    REQUIRE(menus.size() == 1);
    CHECK(menus.front() == id);
    CHECK(target == panel); // el menú sale anclado al mini-panel
    // La pulsación larga de la tarjeta lleva al mismo menú
    rig.zone.cardFor(id)->onMenu();
    CHECK(menus.size() == 2);
}
