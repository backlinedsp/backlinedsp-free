// WS-073: la tarjeta de plugin, su mini-panel y las miniaturas contra el motor real en proceso (audio simulado, plugin
// de prueba con editor). El caso [window] hace que el motor cree una ventana de editor de verdad: se abre FUERA de la
// zona visible del escritorio (pantalla virtual, WS-068), sin pedir el primer plano y sólo tras comprobar el primer
// plano y la inactividad del usuario antes de la apertura (WS032B_BEFORE_OPEN); si no se puede, SKIP con el motivo. Sin
// entrada simulada. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "Ws032bSupport.h"
#include "backlinedsp/ui/CardZone.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <iostream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
using namespace backlinedsp::ws032b;

namespace
{
struct ZoneRig
{
    explicit ZoneRig(EditorRig& rigIn, int plugins = 1) : rig(rigIn), zone(rigIn.source)
    {
        zone.setStyle(ThemeMode::Dark, Density::Normal, TextScale::Normal);
        zone.setChannel(ChannelId{1});
        zone.setWindowContext(1002, 300);
        const auto size = zone.zoneSize();
        zone.setBounds(0, 0, size.x, size.y);
        rig.source.setListener(
            [this](const RackChange& change)
            {
                zone.handleChange(change);
                if (rig.screen)
                    rig.screen->refresh();
            });
        (void)plugins;
    }
    ~ZoneRig()
    {
        rig.source.setListener({});
    }
    EditorRig& rig;
    CardZone zone;
};

/// El slot de ese plugin en el estado de la fuente (el canal 1 de la sesión de prueba ya trae otros dos plugins).
SlotView slotOf(EditorRig& rig, PluginId plugin)
{
    for (const auto& channel : rig.source.state().channels)
        for (const auto& slot : channel.slots)
            if (slot.id == plugin)
                return slot;
    return {};
}

float paramValue(EditorRig& rig, PluginId plugin, ParamId param)
{
    const auto detail = rig.source.pluginDetail(plugin);
    for (const auto& p : detail.params)
        if (p.id == param)
            return p.value;
    return -1.0f;
}

juce::MouseEvent mouseAt(juce::Component& c, float x, bool dragged = false)
{
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), {x, 5.0f}, juce::ModifierKeys(), 0.0f,
                            0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), {x, 5.0f},
                            juce::Time::getCurrentTime(), 1, dragged);
}
} // namespace

TEST_CASE("ws073 real: the card shows the real slot and param.set from the mini-panel reaches the engine",
          "[ws073][real]")
{
    ProbeExtraParams extra;
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).params.size() >= 4; }));
    ZoneRig zr(rig);
    zr.zone.refresh();
    auto* card = zr.zone.cardFor(id);
    REQUIRE(card != nullptr);
    CHECK(card->model().name == kEditorPlugin);
    CHECK(card->model().format == "VST3");
    CHECK(card->model().state == CardState::Active);

    zr.zone.activateCard(id);
    auto* panel = zr.zone.panel();
    REQUIRE(panel != nullptr);
    REQUIRE(panel->paramCount() >= 2);

    // param.set (un toque / tecla): el estado real del motor cambia.
    const auto param = panel->shownIds().front();
    const float before = paramValue(rig, id, param);
    const float target = before > 0.5f ? 0.15f : 0.85f;
    panel->bar(0).onNormChanged(target);
    REQUIRE(rig.waitFor([&] { return std::abs(paramValue(rig, id, param) - target) < 0.01f; }));
    const auto raw = rig.rawState();
    CHECK(std::abs(raw["plugins"][toString(id)]["params"][std::to_string(param.value)]["value"].get<float>() - target) <
          0.01f);
    // El texto de la barra es el del motor tras el delta.
    REQUIRE(rig.waitFor([&] { return panel->bar(0).param().norm == paramValue(rig, id, param); }));

    // Un arrastre: el motor ve el gesto del cliente y al soltar lo cierra con el último valor.
    auto& bar = panel->bar(0);
    REQUIRE(bar.getWidth() > 100);
    bar.mouseDown(mouseAt(bar, 70.0f));
    REQUIRE(rig.waitFor(
        [&]
        {
            for (const auto& p : rig.source.pluginDetail(id).params)
                if (p.id == param)
                    return p.gestureSource == "client";
            return false;
        }));
    const float direction = bar.param().norm > 0.5f ? -1.0f : 1.0f;
    for (int i = 1; i <= 10; ++i)
        bar.mouseDrag(mouseAt(bar, 70.0f + direction * static_cast<float>(i) * 3.0f, true));
    const float last = bar.param().norm;
    bar.mouseUp(mouseAt(bar, 100.0f, true));
    REQUIRE(rig.waitFor([&] { return std::abs(paramValue(rig, id, param) - last) < 0.01f; }));
    REQUIRE(rig.waitFor(
        [&]
        {
            for (const auto& p : rig.source.pluginDetail(id).params)
                if (p.id == param)
                    return p.gestureSource.empty();
            return false;
        }));
}

TEST_CASE("ws073 real: a plugin that was never opened answers noThumbnail and the card keeps its initials",
          "[ws073][real][thumbnail]")
{
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    ZoneRig zr(rig);
    zr.zone.refresh();
    CHECK_FALSE(slotOf(rig, id).thumbnail.present());
    CHECK(rig.source.thumbnailPayload(id) == nullptr);
    CHECK(rig.source.requestThumbnail(PluginId{9999}, 128) == CommandResult::NotFound);

    REQUIRE(rig.source.requestThumbnail(id, 128) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.thumbnailPayload(id) != nullptr; }));
    const auto payload = rig.source.thumbnailPayload(id);
    CHECK(payload->none);
    CHECK(payload->bytes.empty());
    // La respuesta de miniaturas no es un aviso para el usuario: no sale por la barra de estado.
    CHECK(rig.outcomeOf("plugin.thumbnail") == nullptr);
    CHECK_FALSE(zr.zone.cardFor(id)->model().thumbnail.isValid());
}

TEST_CASE("ws073 real: the editor thumbnail travels as a JPEG and the Rack card neither asks for it nor decodes it",
          "[ws073][real][thumbnail][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    EditorRig rig;
    const auto id = rig.addPlugin(kEditorPlugin);
    REQUIRE(id.value != 0);
    auto& screen = rig.makeScreen(id, EditorRig::offscreenOrigin());
    ZoneRig zr(rig);
    zr.zone.refresh();
    REQUIRE(zr.zone.cardFor(id) != nullptr);
    CHECK_FALSE(zr.zone.cardFor(id)->model().thumbnail.isValid());

    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Visible; }));
    // El motor captura a los 0,8 s y publica los metadatos. WS-210: la tarjeta del Rack ya no pide la imagen (la pide
    // la Cadena con «Miniaturas» encendido): aquí se pide a mano, como lo haría ella.
    const bool published = rig.waitFor([&] { return slotOf(rig, id).thumbnail.present(); }, std::chrono::seconds(20));
    if (!published)
        std::cerr << "[dbg] plugins=" << rig.rawState()["plugins"].dump()
                  << " editors=" << rig.rawState()["editors"].dump() << std::endl;
    REQUIRE(published);
    const auto meta = slotOf(rig, id).thumbnail;
    CHECK(meta.live);
    CHECK(meta.width > 0);
    // WS-209 (c): la columna de la cadena de la pantalla (makeScreen) sí pide la miniatura de sus tarjetas visibles,
    // así que ya puede haber payload; lo que sigue sin pedirla ni decodificarla es la tarjeta del Rack (comprobado más
    // abajo).
    const int askedWidth = thumbnailRequestWidth(zr.zone.metrics().thumbWidth);
    REQUIRE(rig.source.requestThumbnail(id, askedWidth) == CommandResult::Ok);
    REQUIRE(rig.waitFor(
        [&]
        {
            const auto p = rig.source.thumbnailPayload(id);
            return p != nullptr && p->maxWidth == askedWidth &&
                   p->width <= p->maxWidth; // WS-209 (c): puede haber llegado antes una de la columna
        },
        std::chrono::seconds(10)));
    const auto payload = rig.source.thumbnailPayload(id);
    REQUIRE_FALSE(payload->none);
    CHECK(payload->mime == "image/jpeg");
    CHECK(payload->bytes.size() > 100);
    CHECK(payload->width <= payload->maxWidth);
    CHECK(payload->maxWidth == askedWidth);

    ThumbnailCache cache; // lo que hace la Cadena con el payload: decodificarlo una vez
    const auto image = cache.imageFor(id, payload);
    REQUIRE(image.isValid());
    CHECK(image.getWidth() == payload->width);
    // No es la imagen en negro de una captura fallida: el editor de prueba se pinta con un fondo azul pizarra.
    const auto centre = image.getPixelAt(image.getWidth() / 2, image.getHeight() / 2);
    CHECK(centre.getBlue() > 60);
    // WS-210: la tarjeta del Rack no la lleva ni la decodifica; el módulo sigue con la miniatura de trazo.
    CHECK_FALSE(zr.zone.cardFor(id)->model().thumbnail.isValid());
    CHECK_FALSE(zr.zone.cardFor(id)->layout().sketch.isEmpty());
    CHECK(zr.zone.thumbnails().decodeCount() == 0);

    // Cerrar el editor no borra la miniatura (sobrevive hasta quitar el plugin).
    REQUIRE(rig.source.closeEditor(id) == CommandResult::Ok);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(id).editor == EditorStatus::Closed; }));
    CHECK(slotOf(rig, id).thumbnail.present());
    CHECK(rig.source.thumbnailPayload(id) != nullptr);
}

// Capturas con el motor real (no es un test: oculto, se lanza a mano):
//   WS073_OUT=<carpeta> backlinedsp-appshell-tests "[ws073-capture]"
// Abre el editor de ProbeEditor en una pantalla virtual (con la guarda de primer plano e inactividad), espera su
// miniatura real y guarda la zona de tarjetas en 3 densidades x 2 temas, con el mini-panel abierto.
namespace
{
class Backdrop final : public juce::Component
{
public:
    explicit Backdrop(juce::Colour colour) : colour_(colour)
    {
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(colour_);
    }

private:
    juce::Colour colour_;
};

bool savePng(juce::Component& component, const juce::File& file)
{
    const auto image = component.createComponentSnapshot(component.getLocalBounds(), true, 1.0f);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        return png.writeImageToStream(image, *stream);
    }
    return false;
}
} // namespace

TEST_CASE("ws073 real capture: the strip with the real editor thumbnail", "[.][ws073-capture][window]")
{
    WS_NO_FOREGROUND_STEAL(); // WS-131: vigilancia de primer plano durante la prueba
    const auto* out = std::getenv("WS073_OUT");
    if (out == nullptr || std::string(out).empty())
        SKIP("WS073_OUT sin definir");
    ProbeExtraParams extra;
    EditorRig rig;
    const auto first = rig.addPlugin(kEditorPlugin);
    const auto second = rig.addPlugin(kSecondEditorPlugin);
    const auto third = rig.addPlugin(kNoGuiPlugin);
    REQUIRE(first.value != 0);
    REQUIRE(second.value != 0);
    REQUIRE(third.value != 0);
    auto& screen = rig.makeScreen(first, EditorRig::offscreenOrigin());
    ZoneRig zr(rig);
    zr.zone.refresh();
    WS032B_BEFORE_OPEN(screen);
    screen.openEditor(false);
    REQUIRE(rig.waitFor([&] { return rig.source.pluginDetail(first).editor == EditorStatus::Visible; }));
    REQUIRE(rig.waitFor([&] { return slotOf(rig, first).thumbnail.present(); }, std::chrono::seconds(20)));
    REQUIRE(rig.source.setBypass(second, true) == CommandResult::Ok);
    rig.settle(300);

    const std::pair<Density, const char*> densities[] = {
        {Density::Compact, "compacto"}, {Density::Normal, "normal"}, {Density::Touch, "tactil"}};
    for (const auto& [density, densityName] : densities)
        for (const bool dark : {true, false})
        {
            zr.zone.setStyle(dark ? ThemeMode::Dark : ThemeMode::Light, density, TextScale::Normal);
            const int width = density == Density::Touch ? 340 : 300;
            zr.zone.setWindowContext(786, width);
            zr.zone.setOpenPlugin(first);
            rig.settle(100);
            const auto size = zr.zone.zoneSize();
            const auto& tokens = zr.zone.tokens();
            Backdrop backdrop(juce::Colour(static_cast<juce::uint32>(tokens.bg)));
            backdrop.setSize(size.x + 32, size.y + 32);
            backdrop.addAndMakeVisible(zr.zone);
            zr.zone.setBounds(16, 16, size.x, size.y);
            const auto file =
                juce::File(juce::String(out))
                    .getChildFile(juce::String("05-real-") + densityName + "-" + (dark ? "oscuro" : "claro") + ".png");
            CHECK(savePng(backdrop, file));
            backdrop.removeChildComponent(&zr.zone);
        }
    CHECK(zr.zone.thumbnails().decodeCount() == 0); // WS-210: el Rack ya no decodifica miniaturas
}
