#include "backlinedsp/ui/RackDemo.h"

#include "BacklineDSPDemoData.h"
#include "backlinedsp/session/SessionIo.h"

namespace backlinedsp::ui
{
RackDemo::RackDemo(RackDemoOptions options) : options_(std::move(options))
{
    // Stress: 4 canales x 5 slots activos (sin tope de plugins) para medir el coste real de la vista.
    EditionLimits limits = kFreeEditionLimits;
    if (options_.scenario == MockScenario::Stress)
        limits.pluginInstances = EditionLimits::kUnlimited;

    std::string error;
    if (options_.sessionPath.isNotEmpty())
    {
        const std::filesystem::path file(options_.sessionPath.toStdString());
        if (!MockEngine::loadFile(file, options_.scenario, limits, engine_, error))
            error_ = juce::String::fromUTF8(error.c_str());
    }
    else
    {
        // WS-251: sesión de ejemplo incrustada (sin disco ni rutas del equipo de compilación).
        auto result = backlinedsp::parseSession(
            std::string_view(BacklineDSPDemo::sessionv1example_backline,
                             static_cast<std::size_t>(BacklineDSPDemo::sessionv1example_backlineSize)));
        if (result.session)
        {
            MockEngine::applyScenario(*result.session, options_.scenario);
            engine_ = std::make_unique<MockEngine>(std::move(*result.session), limits);
        }
        else
            error_ = juce::String::fromUTF8("No se pudo cargar la sesión de ejemplo incrustada");
    }

    int width = 1280, height = 720;
    if (engine_)
    {
        RackViewOptions viewOptions;
        viewOptions.density = options_.density;
        viewOptions.theme = options_.theme;
        viewOptions.animate = options_.animate;
        view_ = std::make_unique<RackView>(*engine_, std::move(viewOptions));
        addAndMakeVisible(*view_);
        // WS-033: biblioteca de plugins simulada; favoritos y recientes se guardan en la carpeta de datos del usuario.
        view_->setPluginLibrary(engine_.get(), defaultLibraryPrefsDirectory());
        // WS-034: la pantalla I/O lista los dispositivos reales (sólo listar, nunca abrir) en un hilo propio y sólo al
        // abrir la pantalla; no se enumera nada al arrancar.
        if (options_.realDevices)
            view_->setDeviceScanner(makeDeviceScanner());
        int maxSlots = 0;
        for (const auto& c : engine_->state().channels)
            maxSlots = std::max(maxSlots, static_cast<int>(c.slots.size()));
        height = std::max(height, view_->idealHeight(std::max(maxSlots, 5)));
        width = std::max(width, 5 * ChannelColumn::minWidth(options_.density) + 4 * metricsFor(options_.density).gap +
                                    2 * metricsFor(options_.density).margin);
    }
    setTitle("BacklineDSP Rack (motor simulado)");
    setSize(width, height);

    startMs_ = juce::Time::getMillisecondCounter();
    startTimerHz(30);
}

RackDemo::~RackDemo()
{
    stopTimer();
}

void RackDemo::resized()
{
    if (view_)
        view_->setBounds(getLocalBounds());
}

void RackDemo::paint(juce::Graphics& g)
{
    const Theme theme(options_.theme);
    g.fillAll(theme.background());
    if (error_.isNotEmpty())
    {
        g.setColour(theme.textPrimary());
        g.setFont(theme.uiFont(options_.density));
        g.drawFittedText(error_, getLocalBounds().reduced(24), juce::Justification::centred, 6);
    }
}

void RackDemo::saveScreenshot(const juce::String& path)
{
    if (path.isEmpty())
        return;
    const auto image = createComponentSnapshot(getLocalBounds(), true, 1.0f);
    juce::File file(path);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
}

void RackDemo::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto elapsed = now - startMs_;

    if (options_.screenshotAfterMs > 0 && view_)
    {
        if (stage_ == 0 && elapsed >= static_cast<juce::uint32>(options_.screenshotAfterMs))
        {
            saveScreenshot(options_.screenshotPath);
            if (options_.actions.isEmpty())
                stage_ = 2;
            else
            {
                for (const auto& a : options_.actions)
                    view_->runAction(a);
                afterAtMs_ = now + 600; // deja que la vista procese el cambio y vuelva a pintar
                afterWaitStartMs_ = now;
                stage_ = 1;
            }
        }
        else if (stage_ == 1 && view_->busy() && now - afterWaitStartMs_ < 30000u)
        {
            afterAtMs_ = now + 500; // espera a que acabe la enumeración de dispositivos (hasta 30 s) y deja repintar
        }
        else if (stage_ == 1 && now >= afterAtMs_)
        {
            saveScreenshot(options_.afterScreenshotPath);
            stage_ = 2;
        }
    }

    // Sin captura: las acciones se aplican igualmente (a 1,5 s) para medir CPU con una pantalla concreta abierta.
    if (options_.screenshotAfterMs == 0 && !options_.actions.isEmpty() && view_ && stage_ == 0 && elapsed >= 1500u)
    {
        for (const auto& a : options_.actions)
            view_->runAction(a);
        stage_ = 3; // no termina por sí solo: lo hace --quit-after
    }

    const bool quitByTime =
        options_.quitAfterSeconds > 0 && elapsed >= static_cast<juce::uint32>(options_.quitAfterSeconds) * 1000u;
    if ((stage_ == 2 || quitByTime) && !finished_)
    {
        finished_ = true;
        if (onFinished)
            onFinished();
    }
}
} // namespace backlinedsp::ui
