#include "backlinedsp/ui/SettingsView.h"
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"

#include "backlinedsp/ui/rack/PairingLogic.h"
#include "backlinedsp/ui/rack/SnapshotLogic.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const std::string& text)
{
    return juce::String::fromUTF8(text.c_str(), static_cast<int>(text.size()));
}

/// Líneas que ocupa un texto de este ancho (con un margen del 12 % por las palabras que no caben y saltan de línea).
int linesFor(const std::string& text, const juce::Font& font, int width)
{
    if (text.empty() || width <= 0)
        return 0;
    const int w = juce::GlyphArrangement::getStringWidthInt(font, utf8(text));
    // Margen del 8 % (kerning y palabras que no caben): si no, JUCE aprieta el texto en lugar de saltar de línea.
    return static_cast<double>(w) * 1.08 <= width ? 1
                                                  : static_cast<int>(std::ceil(static_cast<double>(w) * 1.12 / width));
}

constexpr int kSidebarWidth = 220;
constexpr int kSidebarMinTotalWidth = 720;
} // namespace

// ---- Contenido de la sección (dentro del Viewport)
// -------------------------------------------------------------------

class SettingsView::Content final : public WsComponent
{
public:
    enum class Kind
    {
        Heading,
        Body,
        Muted,
        Mono,
        Ok,
        Warn
    };
    struct Text
    {
        juce::Rectangle<int> area;
        juce::String text;
        Kind kind = Kind::Body;
        int maxLines = 1;
        bool bold = false;
    };

    std::vector<Text> texts;
    std::vector<juce::Rectangle<int>> rows; ///< fondos de fila (tabla de snapshots)
    std::vector<std::unique_ptr<WsButton>> buttons;

    Content()
    {
        setInterceptsMouseClicks(false, true);
    }

    void reset()
    {
        texts.clear();
        rows.clear();
        buttons.clear(); // quita también los hijos
    }

    WsButton* add(const juce::String& label, juce::Rectangle<int> bounds, std::function<void()> click, bool enabled,
                  bool selected)
    {
        auto b = std::make_unique<WsButton>(label);
        b->setStyle(theme(), density());
        b->setSelected(selected);
        b->setEnabled(enabled);
        b->setAlpha(enabled ? 1.0f : (selected ? 0.85f : 0.5f)); // la opción en uso sigue legible en sólo lectura
        b->onClick = std::move(click);
        b->setBounds(bounds);
        addAndMakeVisible(*b);
        buttons.push_back(std::move(b));
        return buttons.back().get();
    }

    void paint(juce::Graphics& g) override
    {
        const auto& th = theme();
        const auto d = density();
        g.setColour(th.surfaceRaised());
        for (const auto& r : rows)
            g.fillRoundedRectangle(r.toFloat(), th.cornerRadius());
        for (const auto& t : texts)
        {
            switch (t.kind)
            {
            case Kind::Heading: // WS-180 (e): cabecera de sección en mayúsculas espaciadas (los títulos son texto fijo)
                g.setColour(th.textPrimary());
                g.setFont(console::headerFont(d));
                break;
            case Kind::Body:
                g.setColour(th.textPrimary());
                g.setFont(th.uiFont(d, t.bold));
                break;
            case Kind::Muted:
                g.setColour(th.textSecondary());
                g.setFont(th.uiFont(d, t.bold));
                break;
            case Kind::Mono:
                g.setColour(th.textPrimary());
                g.setFont(th.monoFont(d));
                break;
            case Kind::Ok:
                g.setColour(th.okText());
                g.setFont(th.uiFont(d, true));
                break;
            case Kind::Warn:
                g.setColour(th.warnText());
                g.setFont(th.uiFont(d, true));
                break;
            }
            g.drawFittedText(t.kind == Kind::Heading ? console::headerText(t.text) : t.text, t.area,
                             juce::Justification::topLeft, t.maxLines, 1.0f);
        }
    }

protected:
    void styleChanged() override
    {
        for (auto& b : buttons)
            b->setStyle(theme(), density());
        repaint();
    }
};

// ---- SettingsView ---------------------------------------------------------------------------------------------------

SettingsView::SettingsView(IRackSource& source)
    : source_(source), close_(tr("app.settings.close")), content_(std::make_unique<Content>())
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.settings.title"));
    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    addAndMakeVisible(close_);
    help::set(close_, "settings.close"); // WS-160
    static constexpr const char* kSectionHelp[kSettingsSectionCount] = {
        "settings.section-midi",     "settings.section-tablet",  "settings.section-appearance",
        "settings.section-language", "settings.section-plugins", "settings.section-data"};
    for (std::size_t i = 0; i < kSettingsSectionCount; ++i)
    {
        const auto section = static_cast<SettingsSection>(i);
        auto b = std::make_unique<WsButton>(utf8(settingsSectionTitle(section)));
        help::set(*b, kSectionHelp[i]);
        b->onClick = [this, section] { setSection(section); };
        addAndMakeVisible(*b);
        sectionButtons_.push_back(std::move(b));
    }
    viewport_.setViewedComponent(content_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(16);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover); // con el dedo se arrastra el contenido
    addAndMakeVisible(viewport_);
    addChildComponent(entry_); // WS-083: por encima de todo
}

SettingsView::~SettingsView()
{
    viewport_.setViewedComponent(nullptr, false);
}

void SettingsView::styleChanged()
{
    close_.setStyle(theme(), density());
    for (auto& b : sectionButtons_)
        b->setStyle(theme(), density());
    for (auto& b : extButtons_)
        b->setStyle(theme(), density());
    if (extView_ != nullptr)
        extView_->setStyle(appearance_.theme, density(), appearance_.textScale); // WS-269
    content_->setStyle(theme(), density());
    entry_.setStyle(theme(), density()); // WS-083
    // El contenido se reconstruye en el siguiente refresh (no aquí: este cambio puede venir de un clic en un botón del
    // propio contenido, que no debe destruirse mientras atiende su clic).
    signature_.clear();
    layoutChrome();
    const juce::Component::SafePointer<SettingsView> self(this);
    juce::MessageManager::callAsync(
        [self]
        {
            if (self != nullptr)
                self->refresh(juce::Time::getMillisecondCounter());
        });
}

void SettingsView::setSection(SettingsSection section)
{
    if (section != section_)
        languageChoice_.cancel(); // WS-344: la confirmación no sobrevive a un cambio de sección
    section_ = section;
    extSection_.clear();  // WS-269: una sección de core
    foldersDirty_ = true; // WS-087: al entrar se vuelve a mirar el disco
    if (section == SettingsSection::Plugins)
        refreshFolders(juce::Time::getMillisecondCounter(), true);
    updateSectionSelection();
    viewport_.setViewPosition(0, 0);
    signature_.clear();
    rebuild();
}

void SettingsView::setInfo(const SettingsInfo& info)
{
    info_ = info;
}

void SettingsView::setAppearance(Appearance appearance)
{
    appearance_ = appearance;
}

std::string SettingsView::signature() const
{
    const auto& st = source_.state();
    std::string sig;
    sig += std::to_string(static_cast<int>(section_)) + '|' + (st.showMode ? "S" : "-") + (linked_ ? "L" : "-") + '|';
    sig += "X" + extSection_;
    sig +=
        "|L" + std::string(i18n::language()) + (languageChoice_.pending() ? *languageChoice_.pending() : "-"); // WS-344
    for (const auto& e : extSections_)
        sig += ';' + e.id + (e.locked ? "!" : "=");
    sig += '|';
    sig += std::to_string(static_cast<int>(appearance_.density)) + std::to_string(static_cast<int>(appearance_.theme)) +
           std::to_string(static_cast<int>(appearance_.textScale)) + (appearance_.showThumbnails ? "T" : "t") +
           (appearance_.reduceMotion ? "M" : "m") + (appearance_.compactModeBar ? "B" : "b") + '|' +
           std::to_string(width_) + '|';
    sig += info_.dataDir + '|' + info_.appVersion + '|' + info_.engineVersion + '|' + info_.noticesPath + '|' +
           info_.editionNote + '|' + st.sessionPath + '|';
    sig += std::string(st.network.lan ? "lan" : "off") + std::to_string(st.network.port);
    for (const auto& a : st.network.addresses)
        sig += ',' + a;
    sig += '|';
    for (const auto& d : midi_.devices)
        sig += d.id + '=' + d.name + (d.active ? "*" : "") + ';';
    sig += '|' + midi_.status + '|' + midi_.error + '|' + midi_.learnLine + '|' + (midi_.noDevices ? "n" : "-");
    // WS-087
    sig += "|F" + std::string(folderPrefs_ != nullptr ? "p" : "-") + (folderLibrary_ != nullptr ? "l" : "-") +
           (offerScan_ ? "o" : "-") + (folderMessageOk_ ? "k" : "w") + folderMessage_ + (folderDrag_ ? "d" : "-") +
           (folderScanner_.running ? "r" : "-") + std::to_string(folderScanner_.filesDone) + '/' +
           std::to_string(folderScanner_.filesTotal);
    if (folderScanner_.lastSummary)
        sig += "s" + std::to_string(folderScanner_.lastSummary->found) + "," +
               std::to_string(folderScanner_.lastSummary->failed) + (folderScanner_.lastSummary->cancelled ? "c" : "-");
    for (const auto& r : folderRows_)
        sig += ';' + r.path + '=' + std::to_string(static_cast<int>(r.status)) + r.found;
    for (std::size_t i = 0; i < standardFolders_.size(); ++i)
        sig += ';' + standardFolders_[i].path + (i < standardPresent_.size() && standardPresent_[i] ? "+" : "-");
    // WS-083: colecciones y plantillas
    sig += "|C" + pendingRemove_ + '|' + libraryMessage_ + (libraryMessageOk_ ? "k" : "w") +
           std::string(templates_ != nullptr ? "t" : "-");
    if (folderPrefs_ != nullptr)
        for (const auto& collection : folderPrefs_->collections())
        {
            sig += ';' + collection.id + '=' + collection.name + '#';
            for (const auto& item : collection.items)
                sig += item.name + ':' + item.key.uid + ',';
            if (folderLibrary_ != nullptr)
                sig += 'm' + std::to_string(missingCollectionItems(collection, folderLibrary_->catalog()).size());
        }
    if (templates_ != nullptr)
        for (const auto& t : templates_->templates())
            sig += ';' + t.name + '=' + t.description + t.created + std::to_string(t.plugins.size());
    return sig;
}

void SettingsView::refresh(juce::uint32 nowMs)
{
    const auto& st = source_.state();
    linked_ = st.connection == ConnectionStatus::Connected;
    showMode_ = st.showMode;
    editable_ = settingsEditable(showMode_) && linked_;
    midi_ = describeMidi(st, source_.midiDevices(), linked_, std::nullopt);
    if (section_ == SettingsSection::Plugins)
        refreshFolders(nowMs, false); // WS-087
    if (extView_ != nullptr)
        extView_->tick(static_cast<std::int64_t>(nowMs)); // WS-269: el reloj de 1 s de Ajustes (el de la ventana)
    if (signature() != signature_)
    {
        layoutChrome();
        rebuild();
    }
}

void SettingsView::chooseLanguage(const std::string& code)
{
    languageChoice_.choose(i18n::language(), code); // WS-344: sólo deja la elección pendiente
    scheduleRefresh();
}

void SettingsView::report(CommandResult result)
{
    if (onResult)
        onResult(result);
}

void SettingsView::copy(const std::string& text)
{
    if (onCopy)
        onCopy(text);
    else
        juce::SystemClipboard::copyTextToClipboard(utf8(text));
}

void SettingsView::resized()
{
    layoutChrome();
    rebuild();
}

void SettingsView::layoutChrome()
{
    const auto m = metricsFor(density());
    const auto ui = theme().uiFont(density());
    auto area = getLocalBounds().reduced(m.margin);
    sidebar_ = getWidth() >= kSidebarMinTotalWidth && density() != Density::Touch;

    auto header = area.removeFromTop(m.controlHeight);
    const int closeW = juce::jmax(close_.idealWidth(), 120);
    close_.setBounds(header.removeFromRight(closeW));
    titleArea_ = header;
    area.removeFromTop(m.gap);

    const auto lockText = settingsLockText(showMode_);
    const int lockLines = linesFor(lockText, ui, area.getWidth());
    lockArea_ = lockLines > 0 ? area.removeFromTop(lockLines * (m.fontHeight + 6)) : juce::Rectangle<int>{};
    if (lockLines > 0)
        area.removeFromTop(m.gap);

    if (sidebar_)
    {
        sidebarArea_ = area.removeFromLeft(kSidebarWidth);
        area.removeFromLeft(m.margin);
        int y = sidebarArea_.getY();
        for (auto& b : sectionButtons_)
        {
            b->setBounds(sidebarArea_.getX(), y, sidebarArea_.getWidth(), m.controlHeight);
            y += m.controlHeight + m.gap;
        }
        for (auto& b : extButtons_) // WS-269: tras «Datos y sesión»
        {
            b->setBounds(sidebarArea_.getX(), y, sidebarArea_.getWidth(), m.controlHeight);
            y += m.controlHeight + m.gap;
        }
    }
    else
    {
        sidebarArea_ = {};
        auto tabs = area.removeFromTop(m.controlHeight);
        area.removeFromTop(m.gap);
        const int n = static_cast<int>(sectionButtons_.size() + extButtons_.size());
        const int w = (tabs.getWidth() - (n - 1) * m.gap) / juce::jmax(1, n);
        for (auto& b : sectionButtons_)
        {
            b->setBounds(tabs.removeFromLeft(w));
            tabs.removeFromLeft(m.gap);
        }
        for (auto& b : extButtons_) // WS-269: en la misma fila
        {
            b->setBounds(tabs.removeFromLeft(w));
            tabs.removeFromLeft(m.gap);
        }
    }
    bodyArea_ = area;
    entry_.setBounds(getLocalBounds()); // WS-083
    viewport_.setScrollBarThickness(density() == Density::Touch ? 28 : 16);
    viewport_.setBounds(bodyArea_);
    // WS-180 (e): la barra de desplazamiento vertical (28 px en Táctil) se descuenta SIEMPRE del ancho del contenido.
    // Antes se construía a todo el ancho (aún sin barra) y, al salir la barra, ésta tapaba el borde derecho de la
    // tercera columna de botones («Táctil», «Consola») a 1024 px.
    width_ = juce::jmax(0, bodyArea_.getWidth() - viewport_.getScrollBarThickness());
    updateSectionSelection();
}

void SettingsView::paint(juce::Graphics& g)
{
    const auto& th = theme();
    const auto d = density();
    const auto m = metricsFor(d);
    g.fillAll(th.background());
    g.setColour(th.textPrimary());
    g.setFont(th.uiFontAt(d, static_cast<float>(m.fontHeight) * 1.5f, true));
    g.drawFittedText(tr("app.settings.title"), titleArea_, juce::Justification::centredLeft, 1);
    if (!lockArea_.isEmpty())
    {
        g.setColour(th.warnText());
        g.setFont(th.uiFont(d, true));
        g.drawFittedText(utf8(settingsLockText(showMode_)), lockArea_, juce::Justification::topLeft, 3);
    }
    g.setColour(th.surface());
    g.fillRoundedRectangle(bodyArea_.toFloat(), th.cornerRadius());
    g.setColour(th.outline());
    g.drawRoundedRectangle(bodyArea_.toFloat().reduced(0.5f), th.cornerRadius(), th.hairline());
    if (folderDrag_) // WS-087: hay una carpeta del explorador encima
    {
        g.setColour(Theme::colour(th.palette().selection));
        g.drawRoundedRectangle(bodyArea_.toFloat().reduced(1.5f), th.cornerRadius(), 3.0f);
    }
}

bool SettingsView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose)
            onClose();
        return true;
    }
    if (key == juce::KeyPress::tabKey)
        return false; // el recorrido del foco entre botones es de JUCE
    return true;      // Ajustes se queda con el teclado mientras está abierta
}

// ---- Construcción de cada sección
// -------------------------------------------------------------------------------------

void SettingsView::rebuild()
{
    noDevice_ = refreshDevices_ = pairing_ = copyData_ = copySession_ = revealSession_ = notices_ = export_ =
        exportAs_ = nullptr;
    addFolder_ = scanNow_ = nullptr; // WS-087
    removeFolder_.clear();
    newCollection_ = importTemplate_ = revealTemplates_ = nullptr; // WS-083
    renameCollection_.clear();
    removeCollection_.clear();
    removeItem_.clear();
    renameTemplate_.clear();
    removeTemplate_.clear();
    devices_.clear();
    openMapping_ = nullptr;
    for (auto& d : density_)
        d = nullptr;
    for (auto& t : theme_)
        t = nullptr;
    for (auto& t : textScale_)
        t = nullptr;
    for (auto& t : thumbnails_)
        t = nullptr;
    for (auto& t : reduceMotion_)
        t = nullptr;
    for (auto& t : compactModeBar_)
        t = nullptr;
    language_.clear(); // WS-344
    languageConfirm_ = languageCancel_ = nullptr;
    content_->reset();
    if (!extSection_.empty()) // WS-269: la vista de una sección aportada
    {
        rebuildExtension();
        return;
    }
    if (extView_ != nullptr)
        retireExtensionView();

    const auto d = density();
    const auto m = metricsFor(d);
    const auto& th = theme();
    const auto ui = th.uiFont(d);
    const int lh = m.fontHeight + 6;
    const int width = juce::jmax(320, width_);
    const int inner = width - 2 * m.margin;
    const int x0 = m.margin;
    int y = m.margin;
    const bool editable = editable_;
    using Kind = Content::Kind;

    const auto text = [&](const std::string& s, Kind kind, bool bold = false, int xOffset = 0)
    {
        const auto font =
            kind == Kind::Mono ? th.monoFont(d) : th.uiFont(d, bold || kind == Kind::Ok || kind == Kind::Warn);
        const int lines = juce::jmax(1, linesFor(s, font, inner - xOffset));
        Content::Text t;
        t.area = {x0 + xOffset, y, inner - xOffset, lines * lh};
        t.text = utf8(s);
        t.kind = kind;
        t.maxLines = lines;
        t.bold = bold;
        content_->texts.push_back(std::move(t));
        y += lines * lh + m.gap;
    };
    const auto heading = [&](const std::string& s)
    {
        if (y > m.margin)
            y += m.gap;
        Content::Text t;
        t.area = {x0, y, inner, lh + m.gap};
        t.text = utf8(s);
        t.kind = Kind::Heading;
        content_->texts.push_back(std::move(t));
        y += lh + m.gap;
    };
    const auto button = [&](const std::string& label, int w, std::function<void()> click, bool enabled, bool selected,
                            int x) -> WsButton*
    { return content_->add(utf8(label), {x, y, w, m.controlHeight}, std::move(click), enabled, selected); };

    switch (section_)
    {
    case SettingsSection::Midi:
    {
        heading(i18n::tr("app.settings.midi.heading"));
        {
            const char* mark = midi_.indicator == MidiIndicator::Ok
                                   ? "●  "
                                   : (midi_.indicator == MidiIndicator::Warning ? "▲  " : "○  ");
            const auto kind = midi_.indicator == MidiIndicator::Ok
                                  ? Kind::Ok
                                  : (midi_.indicator == MidiIndicator::Warning ? Kind::Warn : Kind::Muted);
            text(std::string(mark) + midi_.status, kind);
        }
        if (!midi_.error.empty())
            text(i18n::tr("app.settings.midi.lastError", {{"error", std::string_view(midi_.error)}}), Kind::Warn);
        if (!midi_.learnLine.empty())
            text(midi_.learnLine, Kind::Ok);

        heading(i18n::tr("app.settings.midi.deviceHeading"));
        {
            const int w = juce::jmin(inner, 520);
            noDevice_ = button(
                i18n::tr("app.settings.midi.none"), w,
                [this]
                {
                    if (editable_)
                        report(source_.setMidiDevice({}));
                },
                editable, source_.state().control.midiDevice.empty(), x0);
            y += m.controlHeight + m.gap;
            if (midi_.noDevices)
                text(i18n::tr("app.settings.midi.noDevices"), Kind::Muted);
            for (const auto& dev : midi_.devices)
            {
                const auto id = dev.id;
                devices_.push_back(button(
                    dev.active ? i18n::tr("app.settings.midi.deviceInUse", {{"name", std::string_view(dev.name)}})
                               : dev.name,
                    w,
                    [this, id]
                    {
                        if (editable_)
                            report(source_.setMidiDevice(id));
                    },
                    editable, dev.active, x0));
                y += m.controlHeight + m.gap;
            }
            refreshDevices_ = button(
                i18n::tr("app.settings.midi.scan"), juce::jmax(180, m.controlHeight * 4),
                [this]
                {
                    report(source_.refreshMidiDevices());
                    const juce::Component::SafePointer<SettingsView> self(this);
                    juce::MessageManager::callAsync(
                        [self]
                        {
                            if (self != nullptr)
                                self->refresh(juce::Time::getMillisecondCounter());
                        });
                },
                linked_, false, x0);
            y += m.controlHeight + m.gap;
        }

        // ---- WS-114 (d): las asignaciones (Program Change por snapshot, pánico, teclas y mandos) viven en el modo
        // Mapping; aquí sólo queda el dispositivo de entrada.
        heading(i18n::tr("app.settings.midi.assignHeading"));
        text(i18n::tr("app.settings.midi.assignText"), Kind::Muted);
        openMapping_ = button(
            i18n::tr("app.settings.midi.openMapping"), juce::jmax(180, m.controlHeight * 4),
            [this]
            {
                if (onOpenMapping)
                    onOpenMapping();
            },
            true, false, x0);
        y += m.controlHeight + m.gap;
        break;
    }
    case SettingsSection::Tablet:
    {
        const auto& net = source_.state().network;
        heading(i18n::tr("app.settings.tablet.heading"));
        std::string status;
        if (net.lan)
        {
            const auto addresses = orderAddresses(net.addresses);
            if (!addresses.empty())
            {
                const auto url = buildPairingUrl(addresses.front(), net.port);
                status = i18n::tr("app.settings.tablet.lanOpenUrl", {{"url", std::string_view(url)}});
            }
            else
                status = i18n::tr("app.settings.tablet.lanOpenNoAddress");
        }
        else
        {
            status = i18n::tr("app.settings.tablet.lanClosed");
        }
        text(status, net.lan ? Kind::Ok : Kind::Muted);
        text(i18n::tr("app.settings.tablet.pairingText"), Kind::Muted);
        pairing_ = button(
            i18n::tr("app.settings.tablet.openPairing"), juce::jmin(inner, 420),
            [this]
            {
                if (onOpenPairing)
                    onOpenPairing();
            },
            linked_, false, x0);
        y += m.controlHeight + m.gap;
        break;
    }
    case SettingsSection::Appearance:
    {
        heading(i18n::tr("app.settings.appearance.densityHeading"));
        text(i18n::tr("app.settings.appearance.densityText"), Kind::Muted);
        {
            const Density all[3] = {Density::Compact, Density::Normal, Density::Touch};
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            for (int i = 0; i < 3; ++i)
            {
                const auto value = all[i];
                density_[i] = button(
                    densityLabel(value), w,
                    [this, value]
                    {
                        if (editable_ && onDensity)
                            onDensity(value);
                    },
                    editable, appearance_.density == value, x);
                x += w + m.gap;
            }
            y += m.controlHeight + m.gap;
        }
        heading(i18n::tr("app.settings.appearance.themeHeading"));
        text(i18n::tr("app.settings.appearance.themeText"), Kind::Muted);
        {
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            int inRow = 0;
            for (const auto value : kAllThemes) // Estudio, Escenario, Consola, Clásico oscuro, Clásico claro
            {
                if (inRow == 3) // tres por fila, como densidad y texto
                {
                    y += m.controlHeight + m.gap;
                    x = x0;
                    inRow = 0;
                }
                theme_[themeIndex(value)] = button(
                    themeSettingsLabel(value), w,
                    [this, value]
                    {
                        if (editable_ && onTheme)
                            onTheme(value);
                    },
                    editable, appearance_.theme == value, x);
                x += w + m.gap;
                ++inRow;
            }
            y += m.controlHeight + m.gap;
        }
        heading(i18n::tr("app.settings.appearance.textHeading"));
        text(i18n::tr("app.settings.appearance.textText"), Kind::Muted);
        {
            const TextScale all[3] = {TextScale::Normal, TextScale::Large, TextScale::XLarge};
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            for (int i = 0; i < 3; ++i)
            {
                const auto value = all[i];
                textScale_[i] = button(
                    textScaleLabel(value), w,
                    [this, value]
                    {
                        if (editable_ && onTextScale)
                            onTextScale(value);
                    },
                    editable, appearance_.textScale == value, x);
                x += w + m.gap;
            }
            y += m.controlHeight + m.gap;
        }
        heading(i18n::tr("app.settings.appearance.thumbsHeading"));
        text(i18n::tr("app.settings.appearance.thumbsText"), Kind::Muted);
        {
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            for (int i = 1; i >= 0; --i)
            {
                const bool value = i == 1;
                thumbnails_[i] = button(
                    value ? i18n::tr("app.settings.option.yes") : i18n::tr("app.settings.option.no"), w,
                    [this, value]
                    {
                        if (editable_ && onThumbnails)
                            onThumbnails(value);
                    },
                    editable, appearance_.showThumbnails == value, x);
                x += w + m.gap;
            }
            y += m.controlHeight + m.gap;
        }
        heading(i18n::tr("app.settings.appearance.motionHeading"));
        text(i18n::tr("app.settings.appearance.motionText"), Kind::Muted);
        {
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            for (int i = 1; i >= 0; --i)
            {
                const bool value = i == 1;
                reduceMotion_[i] = button(
                    value ? i18n::tr("app.settings.option.yes") : i18n::tr("app.settings.option.no"), w,
                    [this, value]
                    {
                        if (editable_ && onReduceMotion)
                            onReduceMotion(value);
                    },
                    editable, appearance_.reduceMotion == value, x);
                x += w + m.gap;
            }
            y += m.controlHeight + m.gap;
        }
        heading(i18n::tr("app.settings.appearance.compactHeading"));
        text(i18n::tr("app.settings.appearance.compactText"), Kind::Muted);
        {
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            for (int i = 1; i >= 0; --i)
            {
                const bool value = i == 1;
                compactModeBar_[i] = button(
                    value ? i18n::tr("app.settings.option.yes") : i18n::tr("app.settings.option.no"), w,
                    [this, value]
                    {
                        if (editable_ && onCompactModeBar)
                            onCompactModeBar(value);
                    },
                    editable, appearance_.compactModeBar == value, x);
                x += w + m.gap;
            }
            y += m.controlHeight + m.gap;
        }
        text(i18n::tr("app.settings.appearance.footer"), Kind::Muted);
        break;
    }
    case SettingsSection::Language:
    {
        // ---- WS-344: «Idioma». Una fila con cada idioma en su propia lengua (el activo, resaltado), igual que
        // Densidad o Tema. Elegir otro deja una confirmación bilingüe DENTRO del panel; no cambia nada hasta «Confirmar
        // / Confirm».
        const std::string active(i18n::language());
        heading(i18n::tr("app.settings.language.heading"));
        text(i18n::tr("app.settings.language.text"), Kind::Muted);
        const auto options = languageOptions(active);
        {
            const int w = juce::jmax(140, (inner - 2 * m.gap) / 3);
            int x = x0;
            int inRow = 0;
            for (const auto& option : options)
            {
                if (inRow == 3)
                {
                    y += m.controlHeight + m.gap;
                    x = x0;
                    inRow = 0;
                }
                const auto code = option.code;
                language_.emplace_back(
                    code,
                    button(
                        option.name, w,
                        [this, code]
                        {
                            if (editable_)
                                chooseLanguage(code);
                        },
                        editable, languageChoice_.pending() ? *languageChoice_.pending() == code : option.active, x));
                x += w + m.gap;
                ++inRow;
            }
            y += m.controlHeight + m.gap;
        }
        if (const auto& pending = languageChoice_.pending())
        {
            std::string targetName = *pending;
            for (const auto& option : options)
                if (option.code == *pending)
                    targetName = option.name;
            const auto view = describeLanguageConfirm(targetName);
            text(view.text, Kind::Body, true);
            const int w = juce::jmax(180, m.controlHeight * 4);
            languageConfirm_ = button(
                view.confirmLabel, w,
                [this]
                {
                    if (!editable_)
                        return;
                    if (const auto code = languageChoice_.confirm())
                    {
                        scheduleRefresh();
                        if (onLanguage)
                            onLanguage(*code);
                    }
                },
                editable, true, x0);
            languageCancel_ = button(
                view.cancelLabel, w,
                [this]
                {
                    languageChoice_.cancel();
                    scheduleRefresh();
                },
                true, false, x0 + w + m.gap);
            y += m.controlHeight + m.gap;
        }
        break;
    }
    case SettingsSection::Plugins:
    {
        // ---- WS-087: carpetas de escaneo
        heading(i18n::tr("app.settings.plugins.heading"));
        text(i18n::tr("app.settings.plugins.text"), Kind::Muted);
        if (folderPrefs_ == nullptr)
        {
            text(i18n::tr("app.settings.plugins.unavailable"), Kind::Warn);
            break;
        }
        const bool canEdit = settingsEditable(showMode_);
        const int rowH = juce::jmax(m.controlHeight, 2 * lh) + m.gap;
        const int removeW = juce::jmax(100, m.controlHeight * 2 + m.gap);
        const auto rowTexts = [&](int rowY, int textW, const std::string& line1, Kind kind1, bool bold1,
                                  const std::string& line2, Kind kind2)
        {
            Content::Text first;
            first.area = {x0 + m.gap, rowY + m.gap / 2, textW, lh};
            first.text = utf8(line1);
            first.kind = kind1;
            first.bold = bold1;
            content_->texts.push_back(std::move(first));
            Content::Text second;
            second.area = {x0 + m.gap, rowY + m.gap / 2 + lh, textW, lh};
            second.text = utf8(line2);
            second.kind = kind2;
            content_->texts.push_back(std::move(second));
        };

        heading(i18n::tr("app.settings.plugins.standardHeading"));
        for (std::size_t i = 0; i < standardFolders_.size(); ++i)
        {
            const bool present = i < standardPresent_.size() && standardPresent_[i];
            content_->rows.push_back({x0, y, inner, rowH});
            rowTexts(y, juce::jmax(80, inner - 2 * m.gap), standardFolders_[i].path, Kind::Body, false,
                     present ? standardFolders_[i].formats
                             : i18n::tr("app.settings.plugins.standardMissing",
                                        {{"formats", std::string_view(standardFolders_[i].formats)}}),
                     Kind::Muted);
            y += rowH + m.gap;
        }
        text(i18n::tr("app.settings.plugins.standardNote"), Kind::Muted);

        heading(i18n::tr("app.settings.plugins.mineHeading"));
        if (folderRows_.empty())
            text(i18n::tr("app.settings.plugins.mineNone"), Kind::Muted);
        for (std::size_t i = 0; i < folderRows_.size(); ++i)
        {
            const auto& row = folderRows_[i];
            content_->rows.push_back({x0, y, inner, rowH});
            const bool ok = row.status == FolderStatus::Ok;
            const std::string line2 = ok ? (row.found.empty() ? i18n::tr("app.settings.plugins.noneFound") : row.found)
                                         : i18n::tr("app.settings.plugins.skipped",
                                                    {{"status", std::string_view(describeFolderStatus(row.status))}});
            rowTexts(y, juce::jmax(80, inner - removeW - 3 * m.gap), row.path, Kind::Body, true, line2,
                     ok ? (row.found.empty() ? Kind::Muted : Kind::Ok) : Kind::Warn);
            const auto path = row.path;
            removeFolder_.push_back(content_->add(
                tr("app.settings.plugins.remove"),
                {x0 + inner - m.gap - removeW, y + (rowH - m.controlHeight) / 2, removeW, m.controlHeight},
                [this, path]
                {
                    removeScanFolder(path);
                    scheduleRefresh();
                },
                canEdit, false));
            y += rowH + m.gap;
        }

        if (!folderMessage_.empty())
            text(folderMessage_, folderMessageOk_ ? Kind::Ok : Kind::Warn);
        {
            const int addW = juce::jmax(220, m.controlHeight * 5);
            const int scanW = juce::jmax(200, m.controlHeight * 4);
            addFolder_ = button(
                i18n::tr("app.settings.plugins.add"), addW,
                [this]
                {
                    if (!showMode_)
                        pickFolder();
                },
                canEdit, false, x0);
            const bool sameRow = addW + m.gap + scanW <= inner;
            if (!sameRow)
                y += m.controlHeight + m.gap;
            const bool scanning = folderScanner_.running;
            scanNow_ = button(
                scanning ? i18n::tr("app.settings.plugins.scanning") : i18n::tr("app.settings.plugins.scanNow"), scanW,
                [this]
                {
                    report(scanNow());
                    scheduleRefresh();
                },
                canEdit && linked_ && folderLibrary_ != nullptr && !scanning, offerScan_,
                sameRow ? x0 + addW + m.gap : x0);
            y += m.controlHeight + m.gap;
        }
        if (folderScanner_.running)
            text(describeScanProgress(folderScanner_), Kind::Ok);
        else if (folderScanner_.lastSummary)
            text(describeScanSummary(*folderScanner_.lastSummary), Kind::Muted);
        text(i18n::tr("app.settings.plugins.dragNote"), Kind::Muted);

        // ---- WS-083: colecciones de plugins
        heading(i18n::tr("app.settings.plugins.collectionsHeading"));
        text(i18n::tr("app.settings.plugins.collectionsText"), Kind::Muted);
        const auto& catalog = folderLibrary_ != nullptr ? folderLibrary_->catalog() : std::vector<PluginDescription>{};
        const auto& collections = folderPrefs_->collections();
        if (collections.empty())
            text(i18n::tr("app.settings.plugins.collectionsNone"), Kind::Muted);
        const int smallRowH = m.controlHeight + m.gap;
        for (const auto& collection : collections)
        {
            const auto missing = missingCollectionItems(collection, catalog);
            content_->rows.push_back({x0, y, inner, rowH});
            // Una clave por forma (plugins, con o sin no instalados; singular y plural de cada cuenta).
            std::string line2;
            if (missing.empty())
                line2 = i18n::tr("app.settings.plugins.collection.items", {{"count", collection.items.size()}});
            else if (missing.size() == 1)
                line2 = collection.items.size() == 1 ? i18n::tr("app.settings.plugins.collection.oneMissingOne")
                                                     : i18n::tr("app.settings.plugins.collection.manyMissingOne",
                                                                {{"count", collection.items.size()}});
            else
                line2 = i18n::tr("app.settings.plugins.collection.manyMissingMany",
                                 {{"count", collection.items.size()}, {"missing", missing.size()}});
            rowTexts(y, juce::jmax(80, inner - 2 * removeW - 4 * m.gap), collection.name, Kind::Body, true, line2,
                     missing.empty() ? Kind::Muted : Kind::Warn);
            const auto id = collection.id;
            const auto name = collection.name;
            const int by = y + (rowH - m.controlHeight) / 2;
            renameCollection_.push_back(content_->add(
                tr("app.settings.plugins.collection.rename"),
                {x0 + inner - 2 * removeW - 2 * m.gap, by, removeW, m.controlHeight},
                [this, id, name]
                {
                    pendingRemove_.clear();
                    openNameEntry(tr("app.settings.plugins.collection.renameTitle"),
                                  tr("app.settings.plugins.collection.rename"), utf8(name),
                                  [this, id](const juce::String& newName) -> juce::String
                                  {
                                      const auto r = renameCollection(id, newName.toStdString());
                                      if (r == CollectionResult::Ok || r == CollectionResult::NoChange)
                                          return {};
                                      return utf8(describeCollectionResult(r));
                                  });
                },
                canEdit, false));
            const bool confirming = pendingRemove_ == "c:" + id;
            removeCollection_.push_back(content_->add(
                confirming ? tr("app.settings.plugins.confirmRemove") : tr("app.settings.plugins.remove"),
                {x0 + inner - removeW - m.gap, by, removeW, m.controlHeight},
                [this, id]
                {
                    if (pendingRemove_ == "c:" + id)
                        removeCollection(id);
                    else
                    {
                        pendingRemove_ = "c:" + id;
                        libraryMessage_ = i18n::tr("app.settings.plugins.collection.removeHint");
                        libraryMessageOk_ = true;
                    }
                    scheduleRefresh();
                },
                canEdit, confirming));
            y += rowH + m.gap;
            for (const auto& item : collection.items)
            {
                const bool absent = std::any_of(missing.begin(), missing.end(),
                                                [&](const CollectionItem& i) { return i.key == item.key; });
                content_->rows.push_back({x0 + m.gap, y, inner - m.gap, smallRowH});
                Content::Text line;
                line.area = {x0 + 2 * m.gap, y + (smallRowH - lh) / 2, juce::jmax(80, inner - removeW - 5 * m.gap), lh};
                const std::string itemName = item.name.empty() ? item.key.uid : item.name;
                const std::string itemFormat(toString(item.key.format));
                // i18n-keys: app.settings.plugins.collection.item, app.settings.plugins.collection.itemAbsent
                line.text = utf8(i18n::tr(
                    absent ? "app.settings.plugins.collection.itemAbsent" : "app.settings.plugins.collection.item",
                    {{"name", std::string_view(itemName)}, {"format", std::string_view(itemFormat)}}));
                line.kind = absent ? Kind::Warn : Kind::Body;
                content_->texts.push_back(std::move(line));
                const auto key = item.key;
                removeItem_.push_back(content_->add(
                    tr("app.settings.plugins.remove"),
                    {x0 + inner - removeW - m.gap, y + (smallRowH - m.controlHeight) / 2, removeW, m.controlHeight},
                    [this, id, key]
                    {
                        removeCollectionItem(id, key);
                        scheduleRefresh();
                    },
                    canEdit, false));
                y += smallRowH;
            }
            if (!collection.items.empty())
                y += m.gap;
        }
        newCollection_ = button(
            i18n::tr("app.settings.plugins.collection.new"), juce::jmax(220, m.controlHeight * 5),
            [this]
            {
                pendingRemove_.clear();
                openNameEntry(tr("app.settings.plugins.collection.newTitle"),
                              tr("app.settings.plugins.collection.create"), {},
                              [this](const juce::String& name) -> juce::String
                              {
                                  const auto r = createCollection(name.toStdString());
                                  return r == CollectionResult::Ok ? juce::String() : utf8(describeCollectionResult(r));
                              });
            },
            canEdit, false, x0);
        y += m.controlHeight + m.gap;

        // ---- WS-083: plantillas de canal
        heading(i18n::tr("app.settings.templates.heading"));
        text(i18n::tr("app.settings.templates.text"), Kind::Muted);
        if (templates_ == nullptr)
            text(i18n::tr("app.settings.templates.unavailable"), Kind::Warn);
        else
        {
            const auto& list = templates_->templates();
            if (list.empty())
                text(i18n::tr("app.settings.templates.none"), Kind::Muted);
            for (const auto& info : list)
            {
                const int extra = info.description.empty() ? 0 : 1;
                const int h = std::max(m.controlHeight, (2 + extra) * lh) + m.gap;
                content_->rows.push_back({x0, y, inner, h});
                auto summary = transferSummary(static_cast<int>(info.plugins.size()), info.latencyMs, info.sampleRate);
                if (!info.created.empty())
                    summary =
                        i18n::tr("app.settings.templates.summaryCreated",
                                 {{"summary", std::string_view(summary)}, {"created", std::string_view(info.created)}});
                const auto textW = juce::jmax(80, inner - 2 * removeW - 4 * m.gap);
                Content::Text first;
                first.area = {x0 + m.gap, y + m.gap / 2, textW, lh};
                first.text = utf8(info.name);
                first.bold = true;
                content_->texts.push_back(std::move(first));
                Content::Text second;
                second.area = {x0 + m.gap, y + m.gap / 2 + lh, textW, lh};
                second.text = utf8(summary);
                second.kind = Kind::Muted;
                content_->texts.push_back(std::move(second));
                if (extra != 0)
                {
                    Content::Text third;
                    third.area = {x0 + m.gap, y + m.gap / 2 + 2 * lh, textW, lh};
                    third.text = utf8(info.description);
                    third.kind = Kind::Muted;
                    content_->texts.push_back(std::move(third));
                }
                const auto name = info.name;
                const int by = y + (h - m.controlHeight) / 2;
                renameTemplate_.push_back(content_->add(
                    tr("app.settings.plugins.collection.rename"),
                    {x0 + inner - 2 * removeW - 2 * m.gap, by, removeW, m.controlHeight},
                    [this, name]
                    {
                        pendingRemove_.clear();
                        openNameEntry(tr("app.settings.templates.renameTitle"),
                                      tr("app.settings.plugins.collection.rename"), utf8(name),
                                      [this, name](const juce::String& newName) -> juce::String
                                      {
                                          const auto r = renameTemplate(name, newName.toStdString());
                                          if (r == TemplateResult::Ok || r == TemplateResult::NoChange)
                                              return {};
                                          return utf8(describeTemplateResult(r));
                                      });
                    },
                    canEdit, false));
                const bool confirming = pendingRemove_ == "t:" + name;
                removeTemplate_.push_back(content_->add(
                    confirming ? tr("app.settings.plugins.confirmRemove") : tr("app.settings.plugins.remove"),
                    {x0 + inner - removeW - m.gap, by, removeW, m.controlHeight},
                    [this, name]
                    {
                        if (pendingRemove_ == "t:" + name)
                            removeTemplate(name);
                        else
                        {
                            pendingRemove_ = "t:" + name;
                            libraryMessage_ = i18n::tr("app.settings.templates.removeHint");
                            libraryMessageOk_ = true;
                        }
                        scheduleRefresh();
                    },
                    canEdit, confirming));
                y += h + m.gap;
            }
            const int importW = juce::jmax(260, m.controlHeight * 6);
            const int revealW = juce::jmax(280, m.controlHeight * 6);
            importTemplate_ = button(
                i18n::tr("app.settings.templates.import"), importW,
                [this]
                {
                    if (showMode_)
                        return;
                    pendingRemove_.clear();
                    pickRfxFile();
                },
                canEdit, false, x0);
            const bool sameRow = importW + m.gap + revealW <= inner;
            if (!sameRow)
                y += m.controlHeight + m.gap;
            revealTemplates_ = button(
                i18n::tr("app.settings.templates.reveal"), revealW,
                [this]
                {
                    if (!showMode_)
                        revealTemplates();
                },
                canEdit, false, sameRow ? x0 + importW + m.gap : x0);
            y += m.controlHeight + m.gap;
        }
        if (!libraryMessage_.empty())
            text(libraryMessage_, libraryMessageOk_ ? Kind::Ok : Kind::Warn);
        break;
    }
    case SettingsSection::Data:
    {
        DataInfo data;
        const char sep = static_cast<char>(juce::File::getSeparatorChar()); // N7: rutas con el separador del sistema
        data.dataDir = nativePathText(info_.dataDir, sep);
        data.sessionPath = source_.state().sessionPath; // el motor la da con «/»; abajo se muestra y copia la nativa
        const auto nativeSession = nativePathText(data.sessionPath, sep);
        data.appVersion = info_.appVersion;
        data.engineVersion = info_.engineVersion;
        data.noticesPath = info_.noticesPath;
        const int copyW = juce::jmax(150, m.controlHeight * 3);
        heading(i18n::tr("app.settings.data.dirHeading"));
        text(data.dataDir.empty() ? i18n::tr("app.settings.data.unavailable") : data.dataDir, Kind::Mono, false);
        copyData_ = button(
            i18n::tr("app.settings.data.copyPath"), copyW,
            [this, path = data.dataDir]
            {
                if (!path.empty())
                    copy(path);
            },
            !data.dataDir.empty(), false, x0);
        y += m.controlHeight + m.gap;

        heading(i18n::tr("app.settings.data.sessionHeading"));
        text(data.sessionPath.empty() ? describeSessionPath(data) : nativeSession,
             data.sessionPath.empty() ? Kind::Muted : Kind::Mono);
        copySession_ = button(
            i18n::tr("app.settings.data.copyPath"), copyW,
            [this, path = nativeSession]
            {
                if (!path.empty())
                    copy(path);
            },
            !data.sessionPath.empty(), false, x0);
        // WS-249 (b), CA-b9: «Mostrar en el explorador» junto a «Copiar ruta» (sólo desde un clic).
        {
            const int revealW = juce::jmax(250, m.controlHeight * 5);
            const bool sameRow = copyW + m.gap + revealW <= inner;
            if (!sameRow)
                y += m.controlHeight + m.gap;
            revealSession_ = button(
                i18n::tr("app.settings.data.reveal"), revealW,
                [this, path = data.sessionPath]
                {
                    if (!path.empty() && onRevealFile)
                        onRevealFile(path);
                },
                !data.sessionPath.empty(), false, sameRow ? x0 + copyW + m.gap : x0);
        }
        y += m.controlHeight + m.gap;

        heading(i18n::tr("app.settings.data.versionsHeading"));
        text(describeVersions(data), Kind::Body);
        if (!info_.editionNote.empty()) // WS-261: la línea de la edición (la aporta la app, no core/ui)
            text(info_.editionNote, Kind::Muted);

        heading(i18n::tr("app.settings.data.licensesHeading"));
        text(i18n::tr("app.settings.data.licensesText"), Kind::Muted);
        notices_ = button(
            i18n::tr("app.settings.data.openNotices"), juce::jmax(220, m.controlHeight * 5),
            [this]
            {
                if (onOpenNotices)
                    onOpenNotices();
            },
            !data.noticesPath.empty(), false, x0);
        y += m.controlHeight + m.gap;
        if (data.noticesPath.empty())
            text(i18n::tr("app.settings.data.noNotices"), Kind::Muted);

        // WS-051 (b): el informe sólo lee del motor, así que vale también con el modo SHOW activo.
        heading(i18n::tr("app.settings.diagnostics.heading"));
        // dos frases completas unidas por un espacio
        text(i18n::tr("app.settings.diagnostics.text") + " " + diagnosticsPrivacyNotice(), Kind::Muted);
        {
            const int exportW = juce::jmax(300, m.controlHeight * 7);
            const int asW = juce::jmax(160, m.controlHeight * 3);
            export_ = button(
                diagnosticsExportLabel(), exportW, [this] { report(source_.saveDiagnostics(std::nullopt)); }, true,
                false, x0);
            const bool sameRow = exportW + m.gap + asW <= inner;
            if (!sameRow)
                y += m.controlHeight + m.gap;
            exportAs_ = button(
                diagnosticsSaveAsLabel(), asW,
                [this]
                {
                    if (onSaveDiagnosticsAs)
                        onSaveDiagnosticsAs();
                    else
                        report(CommandResult::Unsupported);
                },
                true, false, sameRow ? x0 + exportW + m.gap : x0);
            y += m.controlHeight + m.gap;
        }
        break;
    }
    }

    (void)ui;
    applyHelp();
    contentHeight_ = y + m.margin;
    content_->setBounds(0, 0, width, juce::jmax(contentHeight_, viewport_.getMaximumVisibleHeight()));
    content_->repaint();
    signature_ = signature();
}

// ---- WS-269 (d2b): secciones aportadas por extensiones -------------------------------------------------------------

void SettingsView::updateSectionSelection()
{
    for (std::size_t i = 0; i < sectionButtons_.size(); ++i)
        sectionButtons_[i]->setSelected(extSection_.empty() && i == static_cast<std::size_t>(section_));
    for (std::size_t i = 0; i < extButtons_.size() && i < extSections_.size(); ++i)
        extButtons_[i]->setSelected(extSections_[i].id == extSection_);
}

void SettingsView::retire(std::unique_ptr<juce::Component> component)
{
    if (component == nullptr)
        return;
    component->setVisible(false);
    if (auto* parent = component->getParentComponent())
        parent->removeChildComponent(component.get());
    retired_.push_back(std::move(component));
    // Se destruye en el siguiente turno del hilo de mensajes: quien pidió el cambio puede estar dentro de un clic suyo.
    juce::MessageManager::callAsync(
        [safe = juce::Component::SafePointer<SettingsView>(this)]
        {
            if (safe != nullptr)
                safe->retired_.clear();
        });
}

void SettingsView::retireExtensionView()
{
    if (extView_ == nullptr)
        return;
    extView_->shownChanged(false);
    retire(std::move(extView_));
}

void SettingsView::visibilityChanged()
{
    if (extView_ != nullptr)
        extView_->shownChanged(isVisible());
}

void SettingsView::setExtensionSections(std::vector<SettingsExtSection> sections)
{
    bool same = sections.size() == extSections_.size();
    for (std::size_t i = 0; same && i < sections.size(); ++i)
        same = sections[i].id == extSections_[i].id && sections[i].title == extSections_[i].title &&
               sections[i].helpId == extSections_[i].helpId && sections[i].locked == extSections_[i].locked;
    if (same)
    {
        for (std::size_t i = 0; i < sections.size(); ++i)
            extSections_[i].create = std::move(sections[i].create); // lo visible no cambió: la vista no se toca
        return;
    }
    for (auto& b : extButtons_)
        retire(std::move(b));
    extButtons_.clear();
    extSections_ = std::move(sections);
    for (const auto& section : extSections_)
    {
        auto b = std::make_unique<WsButton>(utf8(section.title));
        b->setStyle(theme(), density());
        if (!section.helpId.empty())
            help::set(*b, section.helpId);
        b->setAlpha(section.locked ? 0.6f : 1.0f);
        b->onClick = [this, id = section.id] { showExtensionSection(id); };
        addAndMakeVisible(*b);
        extButtons_.push_back(std::move(b));
    }
    const bool stillThere = std::any_of(extSections_.begin(), extSections_.end(),
                                        [this](const SettingsExtSection& s) { return s.id == extSection_; });
    if (!extSection_.empty() && !stillThere)
    {
        extSection_.clear(); // la sección elegida ya no existe: vuelve a la de core que había
        retireExtensionView();
    }
    layoutChrome();
    signature_.clear();
    rebuild();
}

bool SettingsView::showExtensionSection(std::string_view id)
{
    const auto it = std::find_if(extSections_.begin(), extSections_.end(),
                                 [id](const SettingsExtSection& s) { return s.id == id; });
    if (it == extSections_.end())
        return false;
    if (extSection_ != id)
        retireExtensionView(); // otra vista
    extSection_ = std::string(id);
    updateSectionSelection();
    viewport_.setViewPosition(0, 0);
    signature_.clear();
    rebuild();
    return true;
}

WsButton* SettingsView::extensionSectionButton(std::string_view id) noexcept
{
    for (std::size_t i = 0; i < extSections_.size() && i < extButtons_.size(); ++i)
        if (extSections_[i].id == id)
            return extButtons_[i].get();
    return nullptr;
}

void SettingsView::rebuildExtension()
{
    const auto it = std::find_if(extSections_.begin(), extSections_.end(),
                                 [this](const SettingsExtSection& s) { return s.id == extSection_; });
    const int width = juce::jmax(320, width_);
    if (it == extSections_.end())
    {
        extSection_.clear();
        retireExtensionView();
        rebuild();
        return;
    }
    // La vista se crea una vez y sólo se vuelve a crear si cambia `editable` (SHOW, enlace o bloqueo).
    const bool wantEditable = editable_ && !it->locked;
    if (extView_ != nullptr && extViewEditable_ != wantEditable)
        retireExtensionView();
    if (extView_ == nullptr && it->create)
    {
        extView_ = it->create(wantEditable);
        extViewEditable_ = wantEditable;
        if (extView_ != nullptr)
        {
            extView_->requestLayout = [safe = juce::Component::SafePointer<SettingsView>(this)]
            {
                if (safe != nullptr && safe->extView_ != nullptr)
                    safe->rebuildExtension(); // sólo vuelve a medir: no recrea nada
            };
            extView_->setStyle(appearance_.theme, density(), appearance_.textScale);
            content_->addAndMakeVisible(*extView_);
            if (isVisible())
                extView_->shownChanged(true);
        }
    }
    int height = 0;
    if (extView_ != nullptr)
    {
        height = extView_->layoutFor(width);
        extView_->setBounds(0, 0, width, height);
    }
    contentHeight_ = height;
    content_->setBounds(0, 0, width, juce::jmax(contentHeight_, viewport_.getMaximumVisibleHeight()));
    content_->repaint();
    signature_ = signature();
}

// WS-160: la ayuda de cada botón del contenido actual. Los botones se recrean en cada `rebuild`, así que se marcan
// aquí, con los punteros que `rebuild` acaba de guardar (los que no existen en la sección actual son nullptr).
void SettingsView::applyHelp()
{
    const auto mark = [](WsButton* b, std::string_view id)
    {
        if (b != nullptr)
            help::set(*b, id);
    };
    const auto markAll = [&](const std::vector<WsButton*>& list, std::string_view id)
    {
        for (auto* b : list)
            mark(b, id);
    };
    mark(noDevice_, "settings.midi-none");
    markAll(devices_, "settings.midi-device");
    mark(refreshDevices_, "settings.midi-refresh");
    mark(openMapping_, "settings.midi-mapping");
    mark(pairing_, "settings.tablet-pairing");
    for (const auto& entry : language_)
        mark(entry.second, "settings.language-option"); // WS-344
    mark(languageConfirm_, "settings.language-confirm");
    mark(languageCancel_, "settings.language-cancel");
    static constexpr const char* kDensity[3] = {"settings.density-compact", "settings.density-normal",
                                                "settings.density-touch"};
    for (int i = 0; i < 3; ++i)
        mark(density_[i], kDensity[i]);
    mark(theme_[themeIndex(ThemeMode::Estudio)], "settings.theme-estudio");
    mark(theme_[themeIndex(ThemeMode::Escenario)], "settings.theme-escenario");
    mark(theme_[themeIndex(ThemeMode::Consola)], "settings.theme-consola");
    mark(theme_[themeIndex(ThemeMode::Dark)], "settings.theme-dark");
    mark(theme_[themeIndex(ThemeMode::Light)], "settings.theme-light");
    static constexpr const char* kScale[3] = {"settings.scale-normal", "settings.scale-large", "settings.scale-xlarge"};
    for (int i = 0; i < 3; ++i)
        mark(textScale_[i], kScale[i]);
    mark(thumbnails_[0], "settings.thumbs-no");
    mark(thumbnails_[1], "settings.thumbs-yes");
    mark(reduceMotion_[0], "settings.motion-no");
    mark(reduceMotion_[1], "settings.motion-yes");
    mark(compactModeBar_[0], "settings.compact-no");
    mark(compactModeBar_[1], "settings.compact-yes");
    markAll(removeFolder_, "settings.folder-remove");
    mark(addFolder_, "settings.folder-add");
    mark(scanNow_, "settings.folder-scan");
    markAll(renameCollection_, "settings.collection-rename");
    markAll(removeCollection_, "settings.collection-remove");
    markAll(removeItem_, "settings.collection-item-remove");
    mark(newCollection_, "settings.collection-new");
    markAll(renameTemplate_, "settings.template-rename");
    markAll(removeTemplate_, "settings.template-remove");
    mark(importTemplate_, "settings.template-import");
    mark(revealTemplates_, "settings.template-reveal");
    mark(copyData_, "settings.data-copy-dir");
    mark(copySession_, "settings.data-copy-session");
    mark(revealSession_, "settings.data-reveal-session");
    mark(notices_, "settings.data-notices");
    mark(export_, "settings.diag-export");
    mark(exportAs_, "settings.diag-save-as");
}

void SettingsView::scrollToEnd()
{
    viewport_.setViewPosition(0, juce::jmax(0, contentHeight_));
}

int SettingsView::contentHeight() const noexcept
{
    return contentHeight_;
}

// ---- Acceso de pruebas ----------------------------------------------------------------------------------------------

WsButton* SettingsView::sectionButton(SettingsSection section) noexcept
{
    const auto i = static_cast<std::size_t>(section);
    return i < sectionButtons_.size() ? sectionButtons_[i].get() : nullptr;
}
WsButton* SettingsView::noDeviceButton() noexcept
{
    return noDevice_;
}
WsButton* SettingsView::deviceButton(std::size_t index) noexcept
{
    return index < devices_.size() ? devices_[index] : nullptr;
}
WsButton* SettingsView::refreshDevicesButton() noexcept
{
    return refreshDevices_;
}
WsButton* SettingsView::openMappingButton() noexcept
{
    return openMapping_;
}
WsButton* SettingsView::densityButton(Density density) noexcept
{
    return density_[static_cast<int>(density)];
}
WsButton* SettingsView::textScaleButton(TextScale scale) noexcept
{
    return textScale_[static_cast<int>(scale)];
}
std::vector<juce::String> SettingsView::contentTexts() const
{
    std::vector<juce::String> out;
    if (content_)
        for (const auto& t : content_->texts)
            out.push_back(t.text);
    return out;
}

WsButton* SettingsView::thumbnailsButton(bool show) noexcept
{
    return thumbnails_[show ? 1 : 0];
}
WsButton* SettingsView::reduceMotionButton(bool reduce) noexcept
{
    return reduceMotion_[reduce ? 1 : 0];
}
WsButton* SettingsView::compactModeBarButton(bool compact) noexcept
{
    return compactModeBar_[compact ? 1 : 0];
}
WsButton* SettingsView::themeButton(ThemeMode mode) noexcept
{
    return theme_[static_cast<int>(mode)];
}
WsButton* SettingsView::languageButton(std::string_view code) noexcept
{
    for (const auto& entry : language_)
        if (entry.first == code)
            return entry.second;
    return nullptr;
}
WsButton* SettingsView::languageConfirmButton() noexcept
{
    return languageConfirm_;
}
WsButton* SettingsView::languageCancelButton() noexcept
{
    return languageCancel_;
}
WsButton* SettingsView::pairingButton() noexcept
{
    return pairing_;
}
WsButton* SettingsView::copyDataButton() noexcept
{
    return copyData_;
}
WsButton* SettingsView::copySessionButton() noexcept
{
    return copySession_;
}
WsButton* SettingsView::exportButton() noexcept
{
    return export_;
}
WsButton* SettingsView::exportAsButton() noexcept
{
    return exportAs_;
}
WsButton* SettingsView::noticesButton() noexcept
{
    return notices_;
}

// ---- Carpetas de escaneo (WS-087) -----------------------------------------------------------------------------------

void SettingsView::setPluginFolders(LibraryPrefs* prefs, IPluginLibrarySource* library)
{
    if (folderPrefs_ == prefs && folderLibrary_ == library)
        return;
    folderPrefs_ = prefs;
    folderLibrary_ = library;
    foldersDirty_ = true;
    folderMessage_.clear();
    offerScan_ = false;
    folderRows_.clear();
    syncExtraPaths();
    signature_.clear();
}

void SettingsView::syncExtraPaths()
{
    if (folderPrefs_ != nullptr && folderLibrary_ != nullptr)
        folderLibrary_->setExtraScanPaths(usableScanFolders(*folderPrefs_));
}

void SettingsView::refreshFolders(juce::uint32 nowMs, bool force)
{
    folderScanner_ = folderLibrary_ != nullptr ? folderLibrary_->scanner() : ScannerState{};
    if (folderPrefs_ == nullptr)
    {
        folderRows_.clear();
        standardFolders_.clear();
        standardPresent_.clear();
        return;
    }
    // El estado del disco se mira al entrar, al cambiar la lista y cada 3 s; el texto de "encontrados" (catálogo en
    // memoria) en cada refresco. Un disco de red caído puede tardar en responder: por eso no es en cada pasada.
    const bool recheck = force || foldersDirty_ || (nowMs - lastFolderCheckMs_) >= 3000u;
    std::vector<ScanFolderRow> rows;
    for (const auto& path : folderPrefs_->scanFolders())
    {
        ScanFolderRow row;
        row.path = path;
        const auto previous = std::find_if(folderRows_.begin(), folderRows_.end(),
                                           [&](const ScanFolderRow& r) { return r.path == path; });
        row.status = (recheck || previous == folderRows_.end()) ? scanFolderStatus(path) : previous->status;
        if (folderLibrary_ != nullptr)
            row.found = describeFolderFound(folderLibrary_->catalog(), path);
        rows.push_back(std::move(row));
    }
    folderRows_ = std::move(rows);
    if (recheck || standardFolders_.empty())
    {
        standardFolders_ = standardScanFolders();
        standardPresent_.clear();
        for (const auto& f : standardFolders_)
            standardPresent_.push_back(scanFolderStatus(f.path) == FolderStatus::Ok);
        lastFolderCheckMs_ = nowMs;
        foldersDirty_ = false;
    }
}

void SettingsView::scheduleRefresh()
{
    const juce::Component::SafePointer<SettingsView> self(this);
    juce::MessageManager::callAsync(
        [self]
        {
            if (self != nullptr)
                self->refresh(juce::Time::getMillisecondCounter());
        });
}

AddFolderResult SettingsView::addScanFolder(const std::string& path)
{
    if (folderPrefs_ == nullptr || showMode_)
        return AddFolderResult::Empty;
    const auto result = folderPrefs_->addScanFolder(path);
    const auto name = normalizeFolderPath(path);
    folderMessage_ = result == AddFolderResult::Added
                         ? i18n::tr("app.settings.plugins.folderAdded",
                                    {{"result", std::string_view(describeAddFolderResult(result))},
                                     {"path", std::string_view(name)}})
                         : describeAddFolderResult(result);
    folderMessageOk_ = result == AddFolderResult::Added || result == AddFolderResult::Duplicate;
    offerScan_ = result == AddFolderResult::Added;
    foldersDirty_ = true;
    syncExtraPaths();
    return result;
}

int SettingsView::dropFolders(const std::vector<std::string>& paths)
{
    int added = 0;
    for (const auto& p : paths)
        if (addScanFolder(p) == AddFolderResult::Added)
            ++added;
    if (added > 1)
    {
        folderMessage_ = i18n::tr("app.settings.plugins.foldersAdded", {{"count", added}});
        folderMessageOk_ = true;
        offerScan_ = true;
    }
    else if (added == 0 && paths.size() > 1)
    {
        folderMessage_ = i18n::tr("app.settings.plugins.noneAdded");
        folderMessageOk_ = false;
        offerScan_ = false;
    }
    return added;
}

bool SettingsView::removeScanFolder(const std::string& path)
{
    if (folderPrefs_ == nullptr || showMode_)
        return false;
    const bool removed = folderPrefs_->removeScanFolder(path);
    if (removed)
    {
        folderMessage_ =
            i18n::tr("app.settings.plugins.folderRemoved", {{"path", std::string_view(normalizeFolderPath(path))}});
        folderMessageOk_ = true;
        offerScan_ = false;
        foldersDirty_ = true;
        syncExtraPaths();
    }
    return removed;
}

CommandResult SettingsView::scanNow()
{
    if (folderPrefs_ == nullptr || folderLibrary_ == nullptr)
        return CommandResult::Unsupported;
    if (showMode_)
        return CommandResult::Locked;
    syncExtraPaths();
    const auto result = folderLibrary_->startScan(false);
    if (result == CommandResult::Ok)
    {
        folderMessage_ = i18n::tr("app.settings.plugins.scanStarted");
        folderMessageOk_ = true;
        offerScan_ = false;
    }
    return result;
}

void SettingsView::pickRfxFile()
{
    const juce::Component::SafePointer<SettingsView> self(this);
    const auto chosen = [self](const std::string& path)
    {
        if (self == nullptr)
            return;
        self->importTemplate(path);
        self->scheduleRefresh();
    };
    // Diálogo nativo (sólo desde un clic real en «Importar .RfxChain…»), por la guarda única de diálogos del sistema.
    runPicker(onPickRfxFile, rfxChooser_, i18n::tr("app.settings.templates.pickTitle"), "*.RfxChain;*.rfxchain", false,
              chosen);
}

void SettingsView::pickFolder()
{
    const juce::Component::SafePointer<SettingsView> self(this);
    const auto chosen = [self](const std::string& path)
    {
        if (self == nullptr)
            return;
        self->addScanFolder(path);
        self->scheduleRefresh();
    };
    // Diálogo nativo: sólo se llega aquí desde un clic real en "Añadir carpeta…".
    runPicker(onPickFolder, folderChooser_, i18n::tr("app.settings.plugins.pickTitle"), "*", true, chosen);
}

void SettingsView::runPicker(const std::function<void(std::function<void(const std::string&)>)>& injected,
                             std::shared_ptr<juce::FileChooser>& holder, const std::string& title, const char* filters,
                             bool folder, std::function<void(const std::string&)> chosen)
{
    // WS-249 (b), ronda 3 (B2-bis): nunca dos diálogos del sistema a la vez y, con uno abierto, cerrar la ventana
    // espera. La guarda es la de la ventana (`AppShell::dialogGate`); se suelta al terminar el diálogo, elegido o no, y
    // entonces avisa de un cierre que esperaba. Los hooks inyectados (pruebas y capturas) pasan por la misma guarda y
    // deben llamar SIEMPRE a su `done`, con "" si se cancela.
    const auto gate = dialogGate_;
    if (!gate->acquire())
        return; // ya hay un diálogo del sistema abierto: no se abre otro
    const auto done = [gate, chosen = std::move(chosen)](const std::string& path)
    {
        if (!path.empty())
            chosen(path);
        gate->release();
    };
    if (injected)
    {
        injected(done);
        return;
    }
    holder = std::make_shared<juce::FileChooser>(utf8(title), juce::File(), filters);
    auto chooser = holder;
    const juce::Component::SafePointer<SettingsView> self(this);
    chooser->launchAsync(folder
                             ? (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories)
                             : (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles),
                         [self, chooser, folder, done](const juce::FileChooser& fc)
                         {
                             if (self != nullptr)
                             {
                                 auto& slot = folder ? self->folderChooser_ : self->rfxChooser_;
                                 if (slot == chooser)
                                     slot.reset();
                             }
                             const auto file = fc.getResult();
                             done(file == juce::File() ? std::string{} : file.getFullPathName().toStdString());
                         });
}

bool SettingsView::isInterestedInFileDrag(const juce::StringArray& files)
{
    if (section_ != SettingsSection::Plugins || folderPrefs_ == nullptr || showMode_ || !isVisible())
        return false;
    for (const auto& f : files)
        if (juce::File(f).isDirectory())
            return true;
    return false;
}

void SettingsView::fileDragEnter(const juce::StringArray&, int, int)
{
    folderDrag_ = true;
    repaint(bodyArea_);
}

void SettingsView::fileDragExit(const juce::StringArray&)
{
    folderDrag_ = false;
    repaint(bodyArea_);
}

void SettingsView::filesDropped(const juce::StringArray& files, int, int)
{
    folderDrag_ = false;
    std::vector<std::string> folders;
    for (const auto& f : files)
        if (juce::File(f).isDirectory())
            folders.push_back(f.toStdString());
    dropFolders(folders);
    refresh(juce::Time::getMillisecondCounter());
    repaint(bodyArea_);
}

// ---- Colecciones y plantillas (WS-083) ------------------------------------------------------------------------------

void SettingsView::setTemplates(TemplateStore* store)
{
    if (templates_ == store)
        return;
    templates_ = store;
    signature_.clear();
}

void SettingsView::libraryChanged(const std::string& message, bool ok)
{
    libraryMessage_ = message;
    libraryMessageOk_ = ok;
    pendingRemove_.clear();
    signature_.clear();
    if (onLibraryChanged)
        onLibraryChanged();
    scheduleRefresh();
}

void SettingsView::openNameEntry(const juce::String& title, const juce::String& confirm, const juce::String& initial,
                                 std::function<juce::String(const juce::String&)> accept)
{
    TextEntryPanel::Config config;
    config.title = title;
    config.nameLabel = tr("app.settings.plugins.nameLabel");
    config.initialName = initial;
    config.confirmText = confirm;
    entry_.onSubmit = [accept = std::move(accept)](const juce::String& name, const juce::String&)
    { return accept(name); };
    entry_.onCancel = {};
    entry_.setBounds(getLocalBounds());
    entry_.open(config);
}

CollectionResult SettingsView::createCollection(const std::string& name)
{
    if (folderPrefs_ == nullptr || showMode_)
        return CollectionResult::NotFound;
    const auto r = folderPrefs_->createCollection(name);
    if (r == CollectionResult::Ok)
        libraryChanged(i18n::tr("app.settings.collection.created", {{"name", std::string_view(name)}}), true);
    else
        libraryChanged(describeCollectionResult(r), false);
    return r;
}

CollectionResult SettingsView::renameCollection(const std::string& id, const std::string& name)
{
    if (folderPrefs_ == nullptr || showMode_)
        return CollectionResult::NotFound;
    const auto r = folderPrefs_->renameCollection(id, name);
    if (r == CollectionResult::Ok)
        libraryChanged(i18n::tr("app.settings.collection.renamed", {{"name", std::string_view(name)}}), true);
    else if (r != CollectionResult::NoChange)
        libraryChanged(describeCollectionResult(r), false);
    return r;
}

bool SettingsView::removeCollection(const std::string& id)
{
    if (folderPrefs_ == nullptr || showMode_)
        return false;
    const auto* found = folderPrefs_->findCollection(id);
    const auto name = found != nullptr ? found->name : std::string{};
    const bool removed = folderPrefs_->removeCollection(id);
    if (removed)
        libraryChanged(i18n::tr("app.settings.collection.removed", {{"name", std::string_view(name)}}), true);
    return removed;
}

bool SettingsView::removeCollectionItem(const std::string& id, const PluginKey& key)
{
    if (folderPrefs_ == nullptr || showMode_)
        return false;
    const bool removed = folderPrefs_->removeFromCollection(id, key);
    if (removed)
        libraryChanged(i18n::tr("app.settings.collection.itemRemoved"), true);
    return removed;
}

TemplateResult SettingsView::renameTemplate(const std::string& name, const std::string& newName)
{
    if (templates_ == nullptr || showMode_)
        return TemplateResult::NotFound;
    const auto r = templates_->rename(name, newName);
    if (r == TemplateResult::Ok)
        libraryChanged(i18n::tr("app.settings.templates.renamed", {{"name", std::string_view(newName)}}), true);
    else if (r != TemplateResult::NoChange)
        libraryChanged(describeTemplateResult(r), false);
    return r;
}

TemplateResult SettingsView::removeTemplate(const std::string& name)
{
    if (templates_ == nullptr || showMode_)
        return TemplateResult::NotFound;
    const auto r = templates_->remove(name);
    if (r == TemplateResult::Ok)
        libraryChanged(i18n::tr("app.settings.templates.removed", {{"name", std::string_view(name)}}), true);
    else
        libraryChanged(describeTemplateResult(r), false);
    return r;
}

TemplateResult SettingsView::importTemplate(const std::string& path)
{
    if (templates_ == nullptr || showMode_)
        return TemplateResult::NotFound;
    std::string name;
    const auto r = templates_->importFile(std::filesystem::path(std::u8string(path.begin(), path.end())), {},
                                          currentDateTimeText(), &name);
    if (r == TemplateResult::Ok)
        libraryChanged(i18n::tr("app.settings.templates.imported", {{"name", std::string_view(name)}}), true);
    else
        libraryChanged(describeTemplateResult(r), false);
    return r;
}

void SettingsView::revealTemplates()
{
    if (templates_ == nullptr || showMode_)
        return;
    templates_->ensureFolder();
    const auto folder = templates_->folder().generic_u8string();
    const std::string path(folder.begin(), folder.end());
    if (onRevealFolder)
        onRevealFolder(path);
    else
        juce::File(utf8(path)).revealToUser(); // abre una ventana del explorador: sólo desde un clic
}

WsButton* SettingsView::newCollectionButton() noexcept
{
    return newCollection_;
}
WsButton* SettingsView::renameCollectionButton(std::size_t row) noexcept
{
    return row < renameCollection_.size() ? renameCollection_[row] : nullptr;
}
WsButton* SettingsView::removeCollectionButton(std::size_t row) noexcept
{
    return row < removeCollection_.size() ? removeCollection_[row] : nullptr;
}
WsButton* SettingsView::removeCollectionItemButton(std::size_t index) noexcept
{
    return index < removeItem_.size() ? removeItem_[index] : nullptr;
}
WsButton* SettingsView::renameTemplateButton(std::size_t row) noexcept
{
    return row < renameTemplate_.size() ? renameTemplate_[row] : nullptr;
}
WsButton* SettingsView::removeTemplateButton(std::size_t row) noexcept
{
    return row < removeTemplate_.size() ? removeTemplate_[row] : nullptr;
}
WsButton* SettingsView::importTemplateButton() noexcept
{
    return importTemplate_;
}
WsButton* SettingsView::revealTemplatesButton() noexcept
{
    return revealTemplates_;
}

WsButton* SettingsView::addFolderButton() noexcept
{
    return addFolder_;
}
WsButton* SettingsView::scanNowButton() noexcept
{
    return scanNow_;
}
WsButton* SettingsView::removeFolderButton(std::size_t row) noexcept
{
    return row < removeFolder_.size() ? removeFolder_[row] : nullptr;
}

std::vector<WsButton*> SettingsView::allButtons()
{
    std::vector<WsButton*> all{&close_};
    for (auto& b : sectionButtons_)
        all.push_back(b.get());
    for (auto& b : extButtons_)
        all.push_back(b.get());
    for (auto& b : content_->buttons)
        all.push_back(b.get());
    return all;
}
} // namespace backlinedsp::ui
