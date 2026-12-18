// WS-093: miniaturas del catálogo en la biblioteca contra el motor real en proceso (ProtocolRackSource, carpeta de
// datos y puertos propios, escáner con el hijo de prueba que describe archivos sintéticos, audio simulado). Antes de
// arrancar el motor se deja un JPEG de catálogo en `<datos>/thumbnails/` para dos de los tres tipos (es lo que guarda
// el motor al ver el editor de un plugin, ADR-0009 decisión 5); el motor lo publica en `plugins.catalog[].thumbnail` y
// lo sirve con `plugin.thumbnail {ref}`. Sin ventanas reales ni dispositivos ni entrada simulada. Nombres de TEST_CASE
// sólo ASCII.

#include "TestTmp.h" // WS-366
#include "WaitUntil.h"
#include "Ws025Support.h"
#include "audio/SimulatedAudioEngine.h"
#include "backlinedsp/plugins/PluginFormat.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/ThumbnailCache.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "plugins/ScannerInternal.h"
#include "plugins/ThumbnailStore.h"

#include <catch2/catch_test_macros.hpp>
#include <optional>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <thread>

using namespace backlinedsp;
using namespace backlinedsp::testing;
using namespace backlinedsp::ui;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

std::uint16_t nextPort()
{
    static std::atomic<int> counter{0};
    // WS-366: ventana de puertos reclamada en exclusiva por este proceso (ver TestTmp.h); antes, una base aleatoria
    // que dos procesos en paralelo podían repetir.
    return static_cast<std::uint16_t>(backlinedsp::testing::testPortWindowBase() + 10 * (counter++ % 50));
}

/// El mismo uid que inventa el hijo de prueba del escáner (FakeScanWorker::uidFor) para un archivo `<nombre>.vst3`.
std::string fakeUid(const std::string& stem)
{
    const std::string format(toString(PluginFormatId::Vst3));
    const auto a = std::hash<std::string>{}(stem + format);
    const auto b = std::hash<std::string>{}(format + "#" + stem);
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%016llX%016llX", static_cast<unsigned long long>(a),
                  static_cast<unsigned long long>(b));
    return buffer;
}

/// Un JPEG de 4:3 con un degradado propio de cada semilla.
std::string makeJpeg(int width, int height, int seed)
{
    juce::Image image(juce::Image::RGB, width, height, true);
    {
        juce::Graphics g(image);
        g.setGradientFill(
            juce::ColourGradient(juce::Colour::fromHSV(static_cast<float>(seed) * 0.31f, 0.7f, 0.9f, 1.0f), 0, 0,
                                 juce::Colour::fromHSV(static_cast<float>(seed) * 0.31f + 0.4f, 0.8f, 0.3f, 1.0f),
                                 static_cast<float>(width), static_cast<float>(height), false));
        g.fillAll();
        g.setColour(juce::Colours::white.withAlpha(0.7f));
        g.fillRect(width / 8, height / 8, width / 3, height / 6);
    }
    juce::MemoryOutputStream out;
    juce::JPEGImageFormat format;
    format.setQuality(0.8f);
    format.writeImageToStream(image, out);
    return {static_cast<const char*>(out.getData()), out.getDataSize()};
}

/// La biblioteca del motor real con un contador de las peticiones de miniatura que le llegan desde la vista.
class CountingLibrary final : public IPluginLibrarySource
{
public:
    explicit CountingLibrary(ProtocolRackSource& source) : source_(source)
    {
    }
    const std::vector<PluginDescription>& catalog() const override
    {
        return source_.catalog();
    }
    const ScannerState& scanner() const override
    {
        return source_.scanner();
    }
    std::vector<BlacklistEntry> blacklist() const override
    {
        return source_.blacklist();
    }
    CommandResult startScan(bool rescanAll) override
    {
        return source_.startScan(rescanAll);
    }
    CommandResult cancelScan() override
    {
        return source_.cancelScan();
    }
    CommandResult unblacklist(const std::string& path) override
    {
        return source_.unblacklist(path);
    }
    CommandResult addPlugin(ChannelId channel, const PluginRef& plugin, int gapIndex) override
    {
        return source_.addPlugin(channel, plugin, gapIndex);
    }
    void setLibraryListener(std::function<void()> listener) override
    {
        source_.setLibraryListener(std::move(listener));
    }
    std::uint64_t catalogThumbnailRevision(const PluginRef& plugin) const override
    {
        return source_.catalogThumbnailRevision(plugin);
    }
    CommandResult requestCatalogThumbnail(const PluginRef& plugin, int maxWidth) override
    {
        const auto result = source_.requestCatalogThumbnail(plugin, maxWidth);
        if (result == CommandResult::Ok)
            sent.push_back({plugin.uid, maxWidth});
        ++calls;
        return result;
    }
    std::shared_ptr<const ThumbnailPayload> catalogThumbnail(const PluginRef& plugin) const override
    {
        return source_.catalogThumbnail(plugin);
    }
    int sentFor(const std::string& uid) const
    {
        return static_cast<int>(std::count_if(sent.begin(), sent.end(), [&](const auto& s) { return s.first == uid; }));
    }

    std::vector<std::pair<std::string, int>> sent; ///< comandos que salieron hacia el motor (uid, maxWidth)
    int calls = 0;

private:
    ProtocolRackSource& source_;
};

/// Motor real con a.vst3, b.vst3 y c.vst3 para el escáner de mentira; a y b traen miniatura de catálogo en disco, c no.
struct Rig
{
    Rig()
        : engine(
              routingSession(),
              [&](EngineOptions& options)
              {
                  options.firstPort = nextPort();
                  options.lastPort = static_cast<std::uint16_t>(options.firstPort + 4);
                  options.autosave = false;
                  // Sin AudioHost (audio apagado) no hay almacén de miniaturas: audio simulado, sin dispositivos.
                  options.audio = EngineAudioMode::Device;
                  options.audioEngineFactory = [] { return std::make_unique<audio_detail::SimulatedAudioEngine>(); };
                  options.pluginFormats = [] { return std::vector<std::unique_ptr<PluginFormat>>{}; };
                  options.remoteUiDirectory = fs::path{};
                  arena.emplace(
                      "ws093-plugins"); // WS-366: única por proceso y por rig (ScratchDir), no derivada del puerto
                  pluginDir = arena->path();
                  fs::create_directories(pluginDir);
                  for (const auto* name : {"a.vst3", "b.vst3", "c.vst3"})
                      std::ofstream(pluginDir / name, std::ios::binary) << "plugin " << name;
                  const auto dir = pluginDir;
                  options.scannerFactory = [dir](PluginCatalog& catalog)
                  {
                      scan_detail::ScannerOptions scanner;
                      scanner.workerExecutable = fs::path(WS_FAKE_WORKER_EXE);
                      scanner.formats = {{PluginFormatId::Vst3, {dir}}};
                      return scan_detail::createScannerWith(catalog, std::move(scanner));
                  };
              },
              [](const fs::path& dataDir)
              {
                  const auto thumbs = dataDir / "thumbnails";
                  fs::create_directories(thumbs);
                  int seed = 1;
                  for (const auto* stem : {"a", "b"})
                  {
                      const auto file =
                          thumbs / (plugins_detail::thumbnailFileStem(PluginFormatId::Vst3, fakeUid(stem)) + ".jpg");
                      std::ofstream(file, std::ios::binary) << makeJpeg(640, 480, seed++);
                  }
              }),
          library(source)
    {
        source.setOutcomeListener([this](const CommandOutcome& outcome) { outcomes.push_back(outcome); });
        source.connect("127.0.0.1", engine.started.port, engine.discovery->token);
        REQUIRE(waitFor([&] { return source.hasState() && source.state().connection == ConnectionStatus::Connected; }));
        rack = std::make_unique<RackView>(source, RackViewOptions{Density::Normal, ThemeMode::Dark, false});
        rack->setPluginLibrary(&library, {});
        rack->setSize(1280, 760);
    }

    ~Rig()
    {
        rack.reset();
        source.disconnect();
        std::error_code ignored;
        fs::remove_all(pluginDir, ignored);
    }

    template <typename Pred> bool waitFor(Pred done, std::chrono::milliseconds timeout = 15000ms)
    {
        return backlinedsp::testing::waitUntil(
                   done,
                   [&]
                   {
                       clock += 0.01;
                       source.update(clock);
                   },
                   timeout)
            .ok;
    }

    bool scanToEnd()
    {
        if (source.startScan(false) != CommandResult::Ok)
            return false;
        return waitFor(
            [&]
            {
                return source.scanner().lastSummary.has_value() && !source.scanner().running &&
                       source.catalog().size() >= 3;
            });
    }

    PluginLibraryView& openDrawer()
    {
        rack->showPlugins(true);
        REQUIRE(rack->pluginsView() != nullptr);
        rack->pluginsView()->refresh();
        REQUIRE(rack->pluginsView()->rowCount() >= 3);
        return *rack->pluginsView();
    }

    static int rowOfUid(PluginLibraryView& view, const std::string& uid)
    {
        for (int i = 0; i < view.rowCount(); ++i)
            if (view.rowPlugin(i)->ref.uid == uid)
                return i;
        return -1;
    }

    std::optional<backlinedsp::testing::ScratchDir> arena;
    fs::path pluginDir;
    TestEngine engine;
    ProtocolRackSource source;
    CountingLibrary library;
    std::unique_ptr<RackView> rack;
    double clock = 0.0;
    std::vector<CommandOutcome> outcomes;
};
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws093 real: the catalog publishes the thumbnail flag only for types with a saved image",
                 "[ws093][real][thumbnail]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    int withImage = 0;
    int without = 0;
    for (const auto& p : rig.source.catalog())
    {
        const auto revision = rig.source.catalogThumbnailRevision(p.ref);
        if (p.ref.uid == fakeUid("a") || p.ref.uid == fakeUid("b"))
        {
            CHECK(revision != 0);
            ++withImage;
        }
        else
        {
            CHECK(revision == 0);
            ++without;
        }
    }
    CHECK(withImage == 2);
    CHECK(without >= 1);
    // Pedir la de un tipo sin imagen publicada ni siquiera sale hacia el motor.
    for (const auto& p : rig.source.catalog())
        if (p.ref.uid == fakeUid("c"))
            CHECK(rig.source.requestCatalogThumbnail(p.ref, 320) == CommandResult::NotFound);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws093 real: a library card receives the engine image and the command is sent once per type",
                 "[ws093][real][thumbnail]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    auto& view = rig.openDrawer();
    const int rowA = Rig::rowOfUid(view, fakeUid("a"));
    const int rowB = Rig::rowOfUid(view, fakeUid("b"));
    const int rowC = Rig::rowOfUid(view, fakeUid("c"));
    REQUIRE(rowA >= 0);
    REQUIRE(rowB >= 0);
    REQUIRE(rowC >= 0);
    REQUIRE(view.cardAt(rowA) != nullptr);
    REQUIRE(view.cardAt(rowB) != nullptr);
    REQUIRE(view.cardAt(rowC) != nullptr);

    // La respuesta llega por la red: tarjeta con imagen, y sin imagen la que no la tiene.
    REQUIRE(rig.waitFor(
        [&]
        { return view.cardAt(rowA)->model().thumbnail.isValid() && view.cardAt(rowB)->model().thumbnail.isValid(); }));
    CHECK_FALSE(view.cardAt(rowC)->model().thumbnail.isValid());
    CHECK(view.cardAt(rowA)->model().thumbnail.getWidth() <= 640);

    CHECK(rig.library.sentFor(fakeUid("a")) == 1);
    CHECK(rig.library.sentFor(fakeUid("b")) == 1);
    CHECK(rig.library.sentFor(fakeUid("c")) == 0); // sin imagen publicada no se pide nada
    for (int i = 0; i < 5; ++i)
    {
        view.refresh();
        view.scrollListTo(view.rowCount() - 1);
        view.scrollListTo(0);
        rig.waitFor([] { return false; }, 30ms);
    }
    CHECK(rig.library.sentFor(fakeUid("a")) == 1);
    CHECK(rig.library.sentFor(fakeUid("b")) == 1);
    CHECK(rig.library.sent.size() == 2);

    // La respuesta de catálogo es interna: no llega a la barra de estado como resultado de un comando.
    for (const auto& outcome : rig.outcomes)
        CHECK(outcome.type != "plugin.thumbnail");

    // La vista previa pide una imagen más ancha del mismo tipo, una sola vez, y la enseña.
    const int firstWidth = rig.library.sent[0].second;
    view.selectRow(rowA);
    REQUIRE(rig.library.sentFor(fakeUid("a")) == 2);
    REQUIRE(rig.waitFor([&] { return !view.previewThumbnailBounds().isEmpty(); }));
    int wide = 0;
    for (const auto& s : rig.library.sent)
        if (s.first == fakeUid("a"))
            wide = std::max(wide, s.second);
    CHECK(wide > firstWidth);
    for (int i = 0; i < 3; ++i)
        view.refresh();
    rig.waitFor([] { return false; }, 100ms);
    CHECK(rig.library.sentFor(fakeUid("a")) == 2);
    CHECK(view.cardAt(rowA)->model().thumbnail.isValid());
}

TEST_CASE_METHOD(JuceFixture, "ws093 real: the catalog image decodes, keeps its revision and respects the asked width",
                 "[ws093][real][thumbnail]")
{
    Rig rig;
    REQUIRE(rig.scanToEnd());
    const PluginDescription* a = nullptr;
    for (const auto& p : rig.source.catalog())
        if (p.ref.uid == fakeUid("a"))
            a = &p;
    REQUIRE(a != nullptr);
    const auto revision = rig.source.catalogThumbnailRevision(a->ref);
    REQUIRE(revision != 0);
    CHECK(rig.source.catalogThumbnail(a->ref) == nullptr); // aún no se pidió

    REQUIRE(rig.source.requestCatalogThumbnail(a->ref, 160) == CommandResult::Ok);
    std::shared_ptr<const ThumbnailPayload> payload;
    REQUIRE(rig.waitFor(
        [&]
        {
            payload = rig.source.catalogThumbnail(a->ref);
            return payload != nullptr;
        }));
    CHECK_FALSE(payload->none);
    CHECK(payload->mime == "image/jpeg");
    CHECK(payload->revision == revision);
    CHECK(payload->width <= 160);
    CHECK(payload->maxWidth == 160);
    const auto image = ThumbnailCache::decode(*payload);
    REQUIRE(image.isValid());
    CHECK(image.getWidth() == payload->width);
    CHECK(image.getHeight() == payload->height);
}
