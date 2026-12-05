#include "backlinedsp/ui/Gallery.h"
#include "backlinedsp/ui/PanicMenu.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const char* s)
{
    return juce::String::fromUTF8(s);
}
} // namespace

Gallery::Gallery(GalleryOptions options)
    : options_(std::move(options)), density_(options_.density), theme_(options_.theme)
{
    setLookAndFeel(&laf_);
    setTitle(utf8("Galer\xc3\xad"
                  "a de widgets"));

    for (auto* c : std::initializer_list<juce::Component*>{&compact_, &normal_, &touch_, &themeButton_, &animateButton_,
                                                           &save_, &recall_, &more_, &mute_, &solo_, &bypass_, &safe_})
        addAndMakeVisible(*c);
    for (auto& f : faders_)
        addAndMakeVisible(f);
    for (auto& l : faderLabels_)
        addAndMakeVisible(l);
    for (auto& m : meters_)
        addAndMakeVisible(m);

    // WS-072: pagina del sistema de diseno v2.
    addAndMakeVisible(designButton_);
    addAndMakeVisible(scaleButton_);
    textScale_ = options_.textScale;
    for (std::size_t p = 0; p < pageButtons_.size(); ++p)
    {
        const auto page = static_cast<DesignPage>(p);
        pageButtons_[p].setText(juce::String::fromUTF8(DesignGallery::pageName(page)));
        pageButtons_[p].onClick = [this, page] { setDesignPage(page); };
        addChildComponent(pageButtons_[p]);
    }
    addChildComponent(designViewport_);
    designViewport_.setViewedComponent(&designGallery_, false);
    designViewport_.setScrollBarsShown(true, false);
    designButton_.onClick = [this] { showDesignSystem(!showDesign_); };
    scaleButton_.onClick = [this]
    {
        setTextScale(textScale_ == TextScale::Normal
                         ? TextScale::Large
                         : (textScale_ == TextScale::Large ? TextScale::XLarge : TextScale::Normal));
    };

    touch_.setText(utf8("T\xc3\xa1"
                        "ctil"));
    compact_.onClick = [this] { setDensity(Density::Compact); };
    normal_.onClick = [this] { setDensity(Density::Normal); };
    touch_.onClick = [this] { setDensity(Density::Touch); };
    themeButton_.onClick = [this]
    { setThemeMode(theme_.mode() == ThemeMode::Dark ? ThemeMode::Light : ThemeMode::Dark); };
    animateButton_.onClick = [this]
    {
        options_.animate = !options_.animate;
        applyStyle();
    };

    // Acciones contextuales: botón visible "⋯", pulsación larga y clic derecho (nada depende de hover).
    more_.onClick = [this] { showContextMenu(more_); };
    recall_.onLongPress = [this] { showContextMenu(recall_); };
    save_.onClick = [this]
    {
        status_ = utf8("Guardar pulsado");
        repaint();
    };
    recall_.onClick = [this]
    {
        status_ = utf8("Recall pulsado (mant\xc3\xa9n pulsado para el men\xc3\xba)");
        repaint();
    };
    // Estados iniciales distintos para que la galería muestre activos e inactivos.
    mute_.setActive(true);
    bypass_.setActive(true);
    safe_.setActive(true);

    for (std::size_t i = 0; i < faders_.size(); ++i)
    {
        faders_[i].setTitle("Fader " + juce::String(static_cast<int>(i) + 1));
        faders_[i].setValueDb(i == 0 ? 0.0f : -6.0f * static_cast<float>(i));
        faderLabels_[i].setDb(faders_[i].valueDb());
        faders_[i].onValueChanged = [this, i](float db) { faderLabels_[i].setDb(db); };
    }

    applyStyle();
    setSize(1280, 720);
    if (options_.designSystem)
        showDesignSystem(true);

    startMs_ = lastTickMs_ = juce::Time::getMillisecondCounter();
    startTimerHz(animationHz);
}

Gallery::~Gallery()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void Gallery::setDensity(Density density)
{
    density_ = density;
    applyStyle();
}

void Gallery::setThemeMode(ThemeMode mode)
{
    theme_ = Theme(mode);
    applyStyle();
}

void Gallery::showDesignSystem(bool show)
{
    showDesign_ = show;
    // Los widgets de la pagina base se esconden mientras se ve la pagina v2 (y vuelven al salir).
    for (auto* c : std::initializer_list<juce::Component*>{&save_, &recall_, &more_, &mute_, &solo_, &bypass_, &safe_})
        c->setVisible(!show);
    for (auto& f : faders_)
        f.setVisible(!show);
    for (auto& l : faderLabels_)
        l.setVisible(!show);
    for (auto& mt : meters_)
        mt.setVisible(!show);
    for (auto& pb : pageButtons_)
        pb.setVisible(show);
    designViewport_.setVisible(show);
    applyStyle();
}

void Gallery::setTextScale(TextScale scale)
{
    textScale_ = scale;
    applyStyle();
}

void Gallery::setDesignPage(DesignPage page)
{
    designGallery_.setPage(page);
    applyStyle();
}

void Gallery::applyStyle()
{
    laf_.setStyle(theme_, density_);
    for (auto* c : std::initializer_list<WsComponent*>{&designButton_, &scaleButton_})
        c->setStyle(theme_, density_);
    for (auto& b : pageButtons_)
        b.setStyle(theme_, density_);
    designButton_.setText(showDesign_ ? "Base" : "Sistema v2");
    scaleButton_.setText(textScale_ == TextScale::Normal
                             ? "Texto: 100 %"
                             : (textScale_ == TextScale::Large ? "Texto: 115 %" : "Texto: 130 %"));
    designGallery_.setStyle(theme_.mode(), density_, textScale_);
    for (std::size_t p = 0; p < pageButtons_.size(); ++p)
        pageButtons_[p].setSelected(designGallery_.page() == static_cast<DesignPage>(p));
    for (auto* c : std::initializer_list<WsComponent*>{&compact_, &normal_, &touch_, &themeButton_, &animateButton_,
                                                       &save_, &recall_, &more_, &mute_, &solo_, &bypass_, &safe_})
        c->setStyle(theme_, density_);
    for (auto& f : faders_)
        f.setStyle(theme_, density_);
    for (auto& l : faderLabels_)
        l.setStyle(theme_, density_);
    for (auto& m : meters_)
        m.setStyle(theme_, density_);

    compact_.setSelected(density_ == Density::Compact);
    normal_.setSelected(density_ == Density::Normal);
    touch_.setSelected(density_ == Density::Touch);
    animateButton_.setText(utf8(options_.animate ? "Animaci\xc3\xb3n: s\xc3\xad" : "Animaci\xc3\xb3n: no"));
    themeButton_.setText(utf8(theme_.mode() == ThemeMode::Dark ? "Tema: oscuro" : "Tema: claro"));

    resized();
    repaint();
}

void Gallery::resized()
{
    const auto dm = metricsFor(density_);
    const int m = dm.margin;
    const int gap = dm.gap;
    const int h = dm.controlHeight;
    const int titleH = dm.fontHeight + 10;
    titles_.clear();

    // Cabecera: densidad, tema y animación
    int x = m;
    for (auto* b : {&compact_, &normal_, &touch_, &themeButton_, &animateButton_, &designButton_, &scaleButton_})
    {
        const int w = std::max(b->idealWidth(), 96);
        b->setBounds(x, m, w, h);
        x += w + gap;
    }

    if (showDesign_)
    {
        // Pagina v2: fila de paginas y, debajo, la galeria en un Viewport (sin scroll propio en las paginas).
        int px = m;
        int rowY = m + h + gap;
        for (auto& pb : pageButtons_)
        {
            const int w = std::max(pb.idealWidth(), 96);
            if (px + w > getWidth() - m && px > m)
            {
                px = m;
                rowY += h + gap;
            }
            pb.setBounds(px, rowY, w, h);
            px += w + gap;
        }
        const int top = rowY + h + gap;
        designViewport_.setBounds(0, top, getWidth(), std::max(0, getHeight() - top));
        const int vw = std::max(1, designViewport_.getMaximumVisibleWidth());
        designGallery_.setSize(vw, 2000);
        designGallery_.setSize(vw, std::max(designGallery_.contentHeight(), designViewport_.getHeight()));
        return;
    }

    const int leftX = m;
    int y = m + h + m;

    titles_.push_back({{leftX, y, 400, titleH}, utf8("Botones (pulsaci\xc3\xb3n larga o \xe2\x8b\xaf = men\xc3\xba)")});
    y += titleH;
    x = leftX;
    for (auto* b : {&save_, &recall_})
    {
        const int w = std::max(b->idealWidth(), 112);
        b->setBounds(x, y, w, h);
        x += w + gap;
    }
    more_.setBounds(x, y, std::max(h, 44), h);
    y += h + m;

    titles_.push_back({{leftX, y, 400, titleH}, utf8("Interruptores de estado M / S / B / SF")});
    y += titleH;
    x = leftX;
    for (auto* t : {&mute_, &solo_, &bypass_, &safe_})
    {
        t->setBounds(x, y, std::max(h, 44), h);
        x += std::max(h, 44) + gap;
    }
    y += h + m;

    titles_.push_back({{leftX, y, 400, titleH}, utf8("Faders (zona de agarre \xe2\x89\xa5 44 px) y valores")});
    y += titleH;

    const int bottom = getHeight() - m;
    const int faderH = std::max(60, bottom - h - gap - y);
    const int labelW = 104;
    x = leftX;
    for (int i = 0; i < faderCount; ++i)
    {
        const int grip = Fader::gripWidth(density_);
        faders_[static_cast<std::size_t>(i)].setBounds(x + (labelW - grip) / 2, y, grip, faderH);
        faderLabels_[static_cast<std::size_t>(i)].setBounds(x, y + faderH + gap, labelW, h);
        x += labelW + gap;
    }

    // Medidores a la derecha
    const int meterW = dm.meterWidth;
    const int metersX = std::max(x + m, getWidth() - m - meterCount * meterW - (meterCount - 1) * gap);
    const int metersTop = m + h + m;
    titles_.push_back({{metersX, metersTop, 500, titleH}, utf8("16 medidores animados a 30 Hz")});
    const int meterH = bottom - (metersTop + titleH);
    for (int i = 0; i < meterCount; ++i)
        meters_[static_cast<std::size_t>(i)].setBounds(metersX + i * (meterW + gap), metersTop + titleH, meterW,
                                                       meterH);
}

void Gallery::paint(juce::Graphics& g)
{
    g.fillAll(theme_.background());
    g.setColour(theme_.textSecondary());
    g.setFont(theme_.uiFont(density_, true));
    for (const auto& t : titles_)
        g.drawText(t.text, t.bounds, juce::Justification::centredLeft, true);

    if (status_.isNotEmpty())
    {
        g.setFont(theme_.uiFont(density_));
        g.setColour(theme_.textPrimary());
        g.drawText(status_,
                   juce::Rectangle<int>(getWidth() - 420, metricsFor(density_).margin,
                                        420 - metricsFor(density_).margin, metricsFor(density_).controlHeight),
                   juce::Justification::centredRight);
    }
}

void Gallery::showContextMenu(juce::Component& target)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel(&laf_);
    for (const char* item : {"Bypass", "Mover", "Reemplazar", "Copiar a otro canal"})
        menu.addItem(utf8(item),
                     [this, name = utf8(item)]
                     {
                         status_ = utf8("Acci\xc3\xb3n: ") + name;
                         repaint();
                     });
    showMenuPanicSafe(std::move(menu), juce::PopupMenu::Options().withTargetComponent(target));
}

void Gallery::animateMeters(double seconds)
{
    const float dt = 1.0f / static_cast<float>(animationHz);
    for (std::size_t i = 0; i < meters_.size(); ++i)
    {
        const float fi = static_cast<float>(i);
        const float t = static_cast<float>(seconds);
        const float env = 0.5f + 0.5f * std::sin(t * (0.9f + 0.07f * fi) + fi * 0.8f);
        const float flutter = 0.5f + 0.5f * std::sin(t * 7.3f + fi * 2.1f);
        const float rms = -46.0f + 40.0f * env + 3.0f * flutter;
        const float instantPeak = rms + 4.0f + 3.0f * flutter;
        peakHold_[i] = std::max(instantPeak, peakHold_[i] - 20.0f * dt);
        meters_[i].setLevels({peakHold_[i], rms});
    }
}

void Gallery::saveScreenshot()
{
    screenshotDone_ = true;
    if (options_.screenshotPath.isEmpty())
        return;
    const auto image = createComponentSnapshot(getLocalBounds(), true, 1.0f);
    juce::File file(options_.screenshotPath);
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
}

void Gallery::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const double seconds = static_cast<double>(now - startMs_) / 1000.0;
    lastTickMs_ = now;

    if (options_.animate)
        animateMeters(seconds);

    if (options_.screenshotAfterMs > 0 && !screenshotDone_ &&
        now - startMs_ >= static_cast<juce::uint32>(options_.screenshotAfterMs))
        saveScreenshot();

    const bool quitByTime = options_.quitAfterSeconds > 0 && seconds >= options_.quitAfterSeconds;
    if ((screenshotDone_ || quitByTime) && !finishedSignalled_)
    {
        finishedSignalled_ = true;
        if (onFinished)
            onFinished();
    }
}
} // namespace backlinedsp::ui
