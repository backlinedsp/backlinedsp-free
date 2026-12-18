#include "backlinedsp/ui/AppShell.h"

#include "backlinedsp/ui/ConsoleStyle.h"
#include "backlinedsp/ui/EngineOwnership.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/rack/DiagnosticsLogic.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h" // WS-253 (b)
#include "backlinedsp/ui/rack/EngineText.h"        // WS-334 (1b)
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/LayerAvoidLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h" // WS-252 (c)
#include "backlinedsp/ui/rack/NoticeLogic.h"
#include "backlinedsp/ui/rack/PaletteLogic.h"
#include "backlinedsp/ui/rack/RackLogic.h"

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

bool sameView(const ShellView& a, const ShellView& b)
{
    return a.phase == b.phase && a.showRack == b.showRack && a.showPanel == b.showPanel &&
           a.showBanner == b.showBanner && a.kind == b.kind && a.title == b.title && a.detail == b.detail &&
           a.actionLabel == b.actionLabel;
}

juce::Colour kindColour(const Theme& theme, NoticeKind kind)
{
    switch (kind)
    {
    case NoticeKind::Info:
        return theme.selection();
    case NoticeKind::Warning:
        return Theme::colour(theme.palette().warning);
    case NoticeKind::Error:
        return Theme::colour(theme.palette().mute);
    }
    return theme.selection();
}
} // namespace

void AppShell::Message::set(NoticeKind kind, const juce::String& title, const juce::String& detail)
{
    kind_ = kind;
    title_ = title;
    detail_ = detail;
    repaint();
}

void AppShell::Message::paint(juce::Graphics& g)
{
    const auto& th = theme();
    const auto d = density();
    const auto m = metricsFor(d);
    const auto area = getLocalBounds();
    const auto accent = kindColour(th, kind_);

    switch (style_)
    {
    case Style::Banner:
    {
        g.fillAll(accent);
        g.setColour(kind_ == NoticeKind::Info ? th.stateText(ControlState::Selected)
                                              : Theme::colour(th.palette().textOnAccent));
        g.setFont(th.uiFont(d, true));
        auto text = area.reduced(m.margin, 0);
        text.removeFromRight(actionReserve_);
        const auto line = detail_.isEmpty() ? title_ : title_ + juce::String::fromUTF8(" \xC2\xB7 ") + detail_;
        g.drawFittedText(line, text, juce::Justification::centredLeft, 1);
        break;
    }
    case Style::Panel:
    {
        g.fillAll(th.background());
        auto box = area.withSizeKeepingCentre(juce::jmin(area.getWidth() - 2 * m.margin, 640), 240)
                       .translated(0, -m.controlHeight);
        g.setColour(accent);
        g.fillRect(box.removeFromTop(4));
        g.setColour(th.textPrimary());
        g.setFont(th.uiFontAt(d, static_cast<float>(m.fontHeight) * 1.8f, true));
        g.drawFittedText(title_, box.removeFromTop(m.controlHeight + m.gap), juce::Justification::centred, 1);
        g.setColour(th.textSecondary());
        g.setFont(th.uiFont(d));
        g.drawFittedText(detail_, box.reduced(0, m.gap), juce::Justification::centredTop, 6);
        break;
    }
    }
}

// ---- Panel de confirmación al cerrar (WS-039 c) ---------------------------------------------------------------------

AppShell::ClosePanel::ClosePanel()
{
    setWantsKeyboardFocus(true);
    setTitle(tr("app.shell.close.a11y"));
}

void AppShell::ClosePanel::styleChanged()
{
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    resized();
}

void AppShell::ClosePanel::show(const CloseView& view)
{
    view_ = view;
    buttons_.clear(); // quita también los hijos
    for (std::size_t i = 0; i < view.choices.size(); ++i)
    {
        auto b = std::make_unique<WsButton>(utf8(view.choices[i].label));
        if (!view.choices[i].helpId.empty()) // WS-249 (b): ayuda propia del botón (sesiones, reiniciar el motor)
            help::set(*b, view.choices[i].helpId);
        else
            switch (
                view.choices[i].action) // WS-160: la ayuda es de la acción, no del rótulo («Reintentar» también guarda)
            {
            case CloseAction::SaveAndQuit:
                help::set(*b, "close.save");
                break;
            case CloseAction::DiscardAndQuit:
                help::set(*b, "close.discard");
                break;
            case CloseAction::Quit:
                help::set(*b, "close.quit");
                break;
            case CloseAction::Cancel:
                help::set(*b, "close.cancel");
                break;
            }
        b->setStyle(theme(), density());
        b->setSelected(i == view.focus);
        b->onClick = [this, action = view.choices[i].action]
        {
            if (onChoice)
                onChoice(action);
        };
        addAndMakeVisible(*b);
        buttons_.push_back(std::move(b));
    }
    setTitle(utf8(view.title));
    resized();
    repaint();
}

void AppShell::ClosePanel::resized()
{
    const auto m = metricsFor(density());
    const auto area = getLocalBounds();
    const int boxW = juce::jmin(area.getWidth() - 2 * m.margin, 600);
    const int titleH = m.controlHeight + m.gap;
    const int detailH = 4 * (m.fontHeight + 4);
    const int buttonsH = buttons_.empty() ? 0 : m.controlHeight + m.margin;
    const int boxH = 4 + m.margin + titleH + detailH + buttonsH + m.margin;
    box_ = juce::Rectangle<int>(boxW, boxH).withCentre(area.getCentre());

    auto inner = box_.reduced(m.margin, 0);
    inner.removeFromTop(4 + m.margin);
    titleArea_ = inner.removeFromTop(titleH);
    detailArea_ = inner.removeFromTop(detailH);
    if (!buttons_.empty())
    {
        auto row = inner.removeFromTop(m.controlHeight + m.margin).removeFromBottom(m.controlHeight);
        for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it)
        {
            const int w = juce::jmax((*it)->idealWidth(), 120);
            (*it)->setBounds(row.removeFromRight(w));
            row.removeFromRight(m.gap);
        }
    }
}

void AppShell::ClosePanel::paint(juce::Graphics& g)
{
    g.excludeClipRegion(hole_); // WS-160 (H2): el botón PÁNICO queda sin oscurecer
    const auto& th = theme();
    const auto d = density();
    const auto m = metricsFor(d);
    g.fillAll(console::scrim(th));
    g.setColour(th.surfaceRaised());
    g.fillRoundedRectangle(box_.toFloat(), th.cornerRadius());
    g.setColour(th.outline());
    g.drawRoundedRectangle(box_.toFloat().reduced(0.5f), th.cornerRadius(), th.hairline());
    g.setColour(kindColour(th, view_.kind)); // la franja de arriba es el estado del aviso (advertencia, error, info)
    g.fillRect(box_.withHeight(4));
    g.setColour(th.textPrimary());
    g.setFont(th.uiFontAt(d, static_cast<float>(m.fontHeight) * 1.4f, true));
    g.drawFittedText(utf8(view_.title), titleArea_, juce::Justification::centredLeft, 1);
    g.setColour(th.textSecondary());
    g.setFont(th.uiFont(d));
    g.drawFittedText(utf8(view_.detail), detailArea_, juce::Justification::topLeft, 4);
}

bool AppShell::ClosePanel::keyPressed(const juce::KeyPress& key)
{
    // Esc = Cancelar, si el panel tiene esa opción (no la tiene mientras guarda).
    if (key == juce::KeyPress::escapeKey)
        for (const auto& choice : view_.choices)
            if (choice.action == CloseAction::Cancel)
            {
                if (onChoice)
                    onChoice(CloseAction::Cancel);
                return true;
            }
    return true; // el panel se queda con el teclado mientras está abierto
}

AppShell::AppShell(IRackSource& source, AppShellOptions options)
    : source_(source), options_(options), theme_(options.theme), action_("")
{
    setTitle("BacklineDSP");
    laf_.setStyle(theme_, options.density);
    setLookAndFeel(&laf_);                  // WS-180 (e): antes de crear ninguna vista
    setCurrentTextScale(options.textScale); // WS-085: antes de crear ninguna vista
    RackViewOptions rackOptions;
    rackOptions.density = options.density;
    rackOptions.theme = options.theme;
    rackOptions.animate = options.animate;
    rackOptions.extensions = options.extensions; // WS-190 (b): el registro vive en el Rack, junto al panel de cortes
    rackOptions.extensionContext = this;
    rack_ = std::make_unique<RackView>(source, rackOptions);
    rack_->setShowThumbnails(options.showThumbnails); // WS-073
    rack_->setReduceMotion(options.reduceMotion);     // WS-093
    rack_->setCompactModeBar(options.compactModeBar); // WS-114 (b)
    if (!options.uiPrefsDir.empty())
        rack_->setUiPrefsDirectory(options.uiPrefsDir); // WS-075: fijados en la tira
    if (options.realDevices)
        rack_->setDeviceScanner(makeDeviceScanner());

    addAndMakeVisible(*rack_);
    // WS-249 (b): la barra de menús (Archivo, Ver, Audio, Ayuda). El modelo pregunta a `currentMenus()` cada vez que se
    // abre un menú, así que siempre refleja SHOW, los recientes y el enlace.
    menuModel_.provider = [this] { return currentMenus(); };
    menuModel_.onCommand = [this](MenuCommand command, const std::string& argument)
    { runMenuCommand(command, argument); };
    // WS-179 (b), PÁNICO con un menú abierto: la ventana emergente de la barra la abre JUCE por dentro con el
    // LookAndFeel de la barra (`MenuBarComponent::showMenu`, que se lo pone al menú), o sea `BacklineDSPLookAndFeel`,
    // cuyo `preparePopupMenuWindow` engancha la guarda al nacer cada ventana (raíz y submenús). Ya no hace falta un
    // gancho.
    menuBar_ = std::make_unique<juce::MenuBarComponent>(&menuModel_);
    menuBar_->setTitle(tr("app.shell.menubar.a11y"));
    addChildComponent(*menuBar_);
    help::set(*menuBar_, "shell.menubar");
    // WS-160: una sola capa de ayuda para toda la ventana (el Rack y las capas de la shell). La del Rack sigue siendo
    // quien lleva el estado del modo («?», PÁNICO, Esc) y se lo cuenta a ésta.
    rack_->helpLayer().setSuppressed(true);
    rack_->helpLayer().onModeChanged = [this](bool on)
    {
        shellHelp_.setMode(on);
        if (!on)
            restoreLayerFocus();
    };
    shellHelp_.setHelpButton(&rack_->modeBar().helpButton());
    shellHelp_.setPassThrough(&rack_->topBar().panicButton()); // PÁNICO funciona siempre, también en modo ayuda
    shellHelp_.onHelpButtonTapped = [this] { rack_->setHelpMode(false); };
    shellHelp_.setEditorGapProvider(
        [this]() -> std::optional<juce::Rectangle<int>>
        {
            if (const auto gap = rack_->dockedEditorGap(); gap.has_value())
                return gap->translated(rack_->getX(), rack_->getY());
            return std::nullopt;
        });
    applyHelpStyle();
    addChildComponent(panel_);
    addChildComponent(banner_);
    // WS-253 (a), ronda 4 (N7 = Q): el indicador único «N cortes · M avisos» de la barra superior abre (o cierra) el
    // panel de avisos y cortes; la parte «Avisos» es la lista de la ventana. Nada se abre solo.
    rack_->enableAlertsPart(true);
    rack_->cutsPanel().alertsList().setEmptyText(i18n::tr("app.shell.alerts.empty"));
    rack_->onAlertAction = [this](const std::string& key) { onCenterAction(key); };
    rack_->onPanelShown = [this](const std::string& id) { alertsPartShown(id == "avisos", id); };
    rack_->onPanelClosed = [this] { alertsPanelClosed(); };
    // Un suceso de una vista interna (ventana flotante movida o cerrada por el motor…) va a la lista de avisos: misma
    // clave = mismo aviso (no se duplica si el motor lo repite).
    rack_->onEvent = [this](const std::string& text, bool affectsSound)
    { postAlert("ui.event:" + text, text, {}, affectsSound, true); };
    addChildComponent(action_);
    addChildComponent(palette_);
    addChildComponent(pairing_);
    settings_ = std::make_unique<SettingsView>(source);
    settings_->setDialogGate(dialogGate_); // WS-249 (b) r3: los selectores de Ajustes pasan por la misma guarda
    addChildComponent(*settings_);
    layerHost_ = std::make_unique<ext::ExtensionLayerHost>(); // WS-353 (c)
    layerHost_->setStyle(theme_.mode(), options.density, options.textScale);
    layerHost_->onCloseRequested = [this] { closeLayer(); };
    layerHost_->onLockAction = [this](const std::string& actionId)
    {
        for (auto& resolved : rack_->extensions().layers())
            if (resolved.contribution.id == layerHost_->layerId() && resolved.owner != nullptr)
            {
                resolved.owner->runAction(actionId, *this);
                return;
            }
    };
    addChildComponent(*layerHost_);
    addChildComponent(closePanel_);
    addChildComponent(alertPanel_); // WS-223: lista de avisos y detalles de la carga
    // WS-160: ayuda de las capas propias de la shell
    help::set(action_, "shell.retry");
    closePanel_.addKeyListener(&helpEscape_);
    settings_->addKeyListener(&helpEscape_);
    layerHost_->addKeyListener(&helpEscape_);
    pairing_.addKeyListener(&helpEscape_);
    palette_.addKeyListener(&helpEscape_);
    palette_.searchBox().addKeyListener(&helpEscape_);
    setWantsKeyboardFocus(true);
    palette_.setStyle(theme_, options.density);
    palette_.onChoose = [this](const PaletteCommand& command) { runPaletteCommand(command); };
    palette_.onClosed = [this]
    {
        syncEditorCover(); // CA-b7: la paleta se cerró (también al elegir una fila)
        restoreFocus();
    };
    rack_->onPaletteRequested = [this]
    {
        if (palette_.isOpen())
            closePalette();
        else
            openPalette();
    };
    // --- WS-037 (b): panel de emparejamiento de tablets
    pairing_.setStyle(theme_, options.density);
    pairing_.onClose = [this] { closePairing(); };
    pairing_.onToggleLan = [this](bool on)
    {
        if (!onSetLan)
        {
            showNotice({NoticeKind::Warning, i18n::tr("app.shell.lan.unavailable")});
            return;
        }
        const auto result = onSetLan(on);
        notifyResult(result);
        if (result == CommandResult::Ok)
            // Se ve (Warning): avisa de un corte breve de la conexión que el usuario va a notar (la parte b decide si
            // sobra).
            showNotice(
                {NoticeKind::Warning, on ? i18n::tr("app.shell.lan.opening") : i18n::tr("app.shell.lan.closing")});
    };
    pairing_.onSelectAddress = [this](std::size_t index)
    {
        pairingSelected_ = index;
        refreshPairing(juce::Time::getMillisecondCounter());
    };
    pairing_.onToggleToken = [this]
    {
        pairingReveal_ = !pairingReveal_;
        refreshPairing(juce::Time::getMillisecondCounter());
    };
    // --- fin WS-037 (b)
    // --- WS-061: pantalla Ajustes. El botón "Ajustes" de la barra inferior la abre; el panel de emparejamiento queda
    // como sección "Tablet" (se abre encima, sin cambios funcionales).
    settings_->setStyle(theme_, options.density);
    settings_->setAppearance({options.density, options.theme, options.textScale, options.showThumbnails,
                              options.reduceMotion, options.compactModeBar});
    rack_->onSettingsRequested = [this] { openSettings(); };
    rack_->onSettingsCloseRequested = [this] { closeSettings(); }; // WS-114 (b): el icono con Ajustes abierta la cierra
    rack_->onBeforeModeChange = [this]
    {
        if (settings_->isVisible()) // WS-114 (b): la franja queda a la vista sobre Ajustes; elegir un modo la cierra
            closeSettings();
        if (layerHost_->isOpen()) // WS-353 (c): y sobre una capa aportada, igual
            closeLayer();
    };
    rack_->onPluginFoldersRequested = [this] { openSettings(SettingsSection::Plugins); }; // WS-087
    rack_->onMidiSettingsRequested = [this] { openSettings(SettingsSection::Midi); }; // WS-114 (d): «Ajustes › MIDI»
    settings_->onOpenMapping = [this] // WS-114 (d): las asignaciones viven en Mapping; Ajustes se cierra al ir
    {
        closeSettings();
        rack_->showMode(Mode::Mapping);
    };
    settings_->onClose = [this] { closeSettings(); };
    settings_->onRevealFile = [this](const std::string& path)
    {
        if (onRevealInExplorer)
            onRevealInExplorer(path); // WS-249 (b): sólo desde un clic en Ajustes › Datos y sesión
    };
    settings_->onLibraryChanged = [this] { rack_->templatesChanged(); }; // WS-083
    settings_->onOpenPairing = [this] { openPairing(); };
    settings_->onResult = [this](CommandResult result) { notifyResult(result); };
    settings_->onOpenNotices = [this]
    {
        if (onOpenNotices)
            onOpenNotices();
    };
    // --- WS-051 (b): informe de diagnóstico. "Guardar como…" (I/O y Ajustes) pasa por exportDiagnosticsAs().
    rack_->onSaveDiagnosticsAs = [this] { exportDiagnosticsAs(); };
    settings_->onSaveDiagnosticsAs = [this] { exportDiagnosticsAs(); };
    // --- fin WS-051 (b)
    // WS-114 (b): cada cambio parte del aspecto vigente y sólo toca su campo, así que un campo nuevo no se pierde.
    const auto change = [this](auto&& edit)
    {
        auto next = appearance();
        edit(next);
        applyAppearance(next);
        if (onAppearanceChanged)
            onAppearanceChanged(next);
    };
    settings_->onDensity = [change](Density density) { change([&](Appearance& a) { a.density = density; }); };
    settings_->onTheme = [change](ThemeMode mode) { change([&](Appearance& a) { a.theme = mode; }); };
    settings_->onTextScale = [change](TextScale scale) { change([&](Appearance& a) { a.textScale = scale; }); };
    settings_->onThumbnails = [change](bool show)
    { change([&](Appearance& a) { a.showThumbnails = show; }); }; // WS-073
    settings_->onReduceMotion = [change](bool reduce)
    { change([&](Appearance& a) { a.reduceMotion = reduce; }); }; // WS-093
    settings_->onCompactModeBar = [change](bool compact)
    { change([&](Appearance& a) { a.compactModeBar = compact; }); }; // WS-114 (b)
    // --- fin WS-061
    settings_->onLanguage = [this](const std::string& language) // WS-344
    {
        if (onLanguageChosen)
            onLanguageChosen(language);
    };
    closePanel_.setStyle(theme_, options.density);
    closePanel_.onChoice = [this](CloseAction action) { chooseClose(action); };
    alertPanel_.setStyle(theme_.mode(), options.density, options.textScale);
    alertPanel_.onAction = [this](const std::string& key) { onCenterAction(key); };
    alertPanel_.onClose = [this] { alertPanelClosed(); };
    alertPanel_.onCopy = [this]
    {
        const auto date = nowText ? nowText() : juce::Time::getCurrentTime().formatted("%Y-%m-%d %H:%M").toStdString();
        const auto text = copyText(loadTracker_.report(), date);
        if (onCopyText)
            onCopyText(text);
        else
            juce::SystemClipboard::copyTextToClipboard(utf8(text));
        showNotice({NoticeKind::Info, i18n::tr("app.shell.alerts.copied")});
    };
    for (auto* m : {&banner_, &panel_})
        m->setStyle(theme_, options.density);
    action_.setStyle(theme_, options.density);
    action_.onClick = [this]
    {
        if (onRetry)
            onRetry();
    };

    rack_->attachExtensions(); // WS-190 (b): la shell ya está construida: ayuda, `attach` y pestañas de las extensiones
    rack_->onExtensionsChanged = [this]
    {
        refreshExtensionSections(); // WS-269 (d2b)
        refreshLayer();             // WS-353 (c): la capa abierta pudo pasar a `Locked` o a ocultarse
    };
    rack_->onSourceChange = [this](const RackChange& change)
    {
        if (!layerHost_->isOpen())
            return;
        // Una capa que no se puede abrir con SHOW (`readOnlyInShow` falso) se cierra al entrar en SHOW, con el mismo
        // motivo que al intentar abrirla.
        if (source_.state().showMode && !layerHost_->readOnlyInShow())
        {
            closeLayer();
            showNotice({NoticeKind::Warning, i18n::tr("app.layer.blockedInShow")});
            return;
        }
        layerHost_->handleChange(change); // WS-353 (c)
    };
    refreshExtensionSections();
    refresh(juce::Time::getMillisecondCounter());
    if (options.autoRefresh)
        startTimerHz(10);
}

AppShell::~AppShell()
{
    stopTimer();
    layerHost_->close(); // WS-353 (c): la vista aportada se va antes que la extensión
#if JUCE_MAC
    if (nativeMenu_)
        juce::MenuBarModel::setMacMainMenu(nullptr);
#endif
    setLookAndFeel(nullptr);
    closePanel_.removeKeyListener(&helpEscape_);
    settings_->removeKeyListener(&helpEscape_);
    layerHost_->removeKeyListener(&helpEscape_);
    pairing_.removeKeyListener(&helpEscape_);
    palette_.removeKeyListener(&helpEscape_);
    palette_.searchBox().removeKeyListener(&helpEscape_);
}

bool AppShell::HelpEscapeListener::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    // WS-160 (H2): lo primero, el atajo de PÁNICO: vale con cualquier capa y su campo de texto (es una combinación con
    // Ctrl/Cmd, que el campo no escribe).
    if (owner_.tryPanicKey(key))
        return true;
    if (!owner_.rack_->helpMode())
        return false;
    if (key == juce::KeyPress::escapeKey)
    {
        owner_.rack_->setHelpMode(false);
        return true;
    }
    // WS-160 (H6): en modo ayuda Intro, Espacio y Tab no ejecutan nada ni mueven el foco a otro control.
    return key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey || key == juce::KeyPress::tabKey;
}

void AppShell::applyHelpStyle()
{
    shellHelp_.setStyle(theme_.mode(), options_.density, currentTextScale());
}

void AppShell::setInputsProvider(std::function<ShellInputs()> provider)
{
    provider_ = std::move(provider);
    refresh(juce::Time::getMillisecondCounter());
}

void AppShell::timerCallback()
{
    refresh(juce::Time::getMillisecondCounter());
}

void AppShell::requestClose()
{
    if (deferClose && deferClose())
        return; // hay un diálogo del sistema abierto: el cierre espera a que termine (CloseFlow lo reintenta)
    if (onCloseRequested)
        onCloseRequested();
    const ShellInputs inputs = provider_ ? provider_() : ShellInputs{};
    const auto& st = source_.state();
    CloseInputs in;
    in.hasState = inputs.hasState;
    in.connection = inputs.connection;
    in.dirty = st.sessionDirty;
    in.showMode = st.showMode;
    in.hasPath = !st.sessionPath.empty();
    in.readOnly = st.sessionReadOnly;                                 // WS-249 (b)
    in.sessionName = displaySessionName(st.showName, st.sessionPath); // WS-347
    const auto view = describeClose(in);
    if (!view.confirm)
    {
        if (onCloseAction)
            onCloseAction(CloseAction::Quit);
        return;
    }
    showCloseView(view);
    if (isShowing())
        closePanel_.grabKeyboardFocus();
    keepHelpFocus();
}

void AppShell::showCloseView(const CloseView& view)
{
    rack_->closeCutsPanel();      // WS-153 (c): el panel de cortes no se queda abierto bajo otra capa de la ventana
    restartConfirmPanel_ = false; // WS-249 (b): sólo `requestRestartConfirm` lo enciende, después de mostrar
    closeView_ = view;
    closePanel_.show(view);
    closePanel_.setVisible(true);
    syncEditorCover();
    layoutAll();
    keepHelpFocus();
}

void AppShell::showSaving(bool closing)
{
    showCloseView(describeSaving(closing));
}

void AppShell::showSaveFailure(const std::string& message, const std::string& discardLabel)
{
    showCloseView(describeSaveFailure(message, discardLabel));
    if (isShowing())
        closePanel_.grabKeyboardFocus();
}

void AppShell::restoreCloseView()
{
    if (viewBeforeSaving_.confirm && !viewBeforeSaving_.choices.empty())
    {
        showCloseView(viewBeforeSaving_);
        if (isShowing())
            closePanel_.grabKeyboardFocus();
    }
    else
    {
        hideClosePanel();
        restoreFocus();
    }
}

void AppShell::hideClosePanel()
{
    closePanel_.setVisible(false);
    syncEditorCover();
}

void AppShell::chooseClose(CloseAction action)
{
    if (restartConfirmPanel_) // WS-249 (b): «¿Reiniciar el motor?» no pasa por el flujo de cierre ni de sesiones
    {
        restartConfirmPanel_ = false;
        hideClosePanel();
        if (action == CloseAction::DiscardAndQuit)
            startRestart();
        else
            restoreFocus();
        return;
    }
    if (action == CloseAction::Cancel)
    {
        hideClosePanel();
        restoreFocus();
        if (onCloseCancelled)
            onCloseCancelled();
        return;
    }
    if (action == CloseAction::SaveAndQuit)
    {
        if (closeView_.confirm && !closeView_.choices.empty())
            viewBeforeSaving_ = closeView_; // por si se cancela el diálogo de «Guardar como…»
        showSaving();
    }
    if (onCloseAction)
        onCloseAction(action);
}

void AppShell::showOutcome(const CommandOutcome& outcome)
{
    // WS-253 (ronda 7, C-N2): quien aplica otra configuración de dispositivo (Canales › Dispositivo o Ajustes) ya ha
    // decidido con qué suena: los fallos de dispositivo vigentes (perdido, no se pudo abrir, el de la sesión no existe)
    // dejan de estar vigentes; quedan en la lista, sin el rojo. Sólo si el motor aceptó la orden.
    if (outcome.type == "audio.setDevice" && outcome.result == CommandResult::Ok)
    {
        bool changed = center_.resolve(kKeyDeviceLost);
        changed = center_.resolve(kKeyDeviceFailed) || changed;
        changed = center_.resolve(kKeyDeviceMissing) || changed;
        if (changed)
            syncCenter();
    }
    if (outcome.type ==
        "notice") // WS-048 (b): aviso del motor (p. ej. plugin.latencyDiffers), no la respuesta a un comando
    {
        if (outcome.errorCode ==
            "session.openFailed") // WS-249 (b): el archivo que se pidió al arrancar no se pudo abrir
        {
            // Persistente (con «✕»); una vez por texto: al reconectar el motor lo vuelve a entregar y no reaparece.
            // WS-334 (2a3): el aviso lleva `args` (la ruta y el motivo): se compone en el idioma de la interfaz. La
            // identidad («una vez por texto») sigue siendo el `message` del motor, nunca el texto compuesto.
            if (openFailedHandled_ != outcome.message && !outcome.message.empty())
            {
                openFailedHandled_ = outcome.message;
                showSessionProblem(
                    composeEngineText(EngineTextKind::Notice, outcome.errorCode, outcome.args, outcome.message));
            }
            return;
        }
        if (outcome.errorCode == "session.recoveryKept") // WS-249 (a), ronda 3: no se pudo apartar el autoguardado
        {
            // Un suceso que el usuario no provocó (la orden de sesión sí se cumplió): entrada de la lista, con texto
            // llano. Tiene su clave: no sustituye a un fallo de sesión («session.problem») que siga a la vista. NO es
            // de la sesión (WS-253 a): habla del autoguardado de la sesión ANTERIOR y llega justo al abrir la nueva; si
            // fuera de sesión, el siguiente refresco (que ve la sesión nueva) la vaciaría y el aviso se perdería.
            centerPut({"session.recoveryKept", NoticeRank::Session, true, textRecoveryKept(), {}, true, false, false});
            syncCenter();
            return;
        }
        if (outcome.loadId != 0) // WS-223 (b): un aviso de la carga de la sesión: va al resumen, no a un aviso suelto
        {
            loadTracker_.onNotice(outcome.loadId,
                                  {outcome.errorCode, outcome.message, outcome.level == "error", outcome.args});
            return;
        }
        if (outcome.errorCode.rfind("data.migrat", 0) == 0) // WS-230 (d): migración de la carpeta de datos
        {
            if (const auto plan = planDataNotice(outcome.errorCode, outcome.message, outcome.level != "info",
                                                 engineNotices_, outcome.args))
            {
                centerUpsert(*plan);
                syncCenter();
            }
            return;
        }
        if (outcome.errorCode == listen::kSoloClearedKey) // WS-252 (c): maqueta 4 de la revisión WS-181 v1
        {
            // Un aviso que no se va solo: el técnico tiene que enterarse de que sus solos ya no están. Su botón lleva a
            // Canales › Dispositivo, donde se elige la escucha.
            centerUpsert({EngineNoticeKind::SoloCleared, listen::kSoloClearedKey, true,
                          listen::soloClearedText(outcome.reason),
                          listen::actionOpenDeviceText()}); // WS-257 (b): el texto dice la causa si el motor la manda
            syncCenter();
            return;
        }
        // WS-253 (b), CA-b4: cada código del motor tiene su sitio (tabla en `EngineAlertsLogic`): el fallo que afecta
        // al sonido va a la lista en ROJO mientras siga vigente; el resto en ámbar; `audio.deviceRestored` apaga el
        // rojo.
        if (isForwardedEngineCode(outcome.errorCode))
        {
            // WS-257 (b): el sujeto del aviso (`nodeId` del plugin o `channelId` del canal) entra en la clave de la
            // fila.
            const std::string subject = outcome.plugin.value != 0    ? toString(outcome.plugin)
                                        : outcome.channel.value != 0 ? toString(outcome.channel)
                                                                     : std::string();
            // WS-334 (1b): `args` compone el texto en el idioma de la interfaz; la identidad de la fila sigue con
            // `message`.
            const auto plan = planEngineAlert(outcome.errorCode, outcome.level, outcome.message, subject,
                                              outcome.reason, outcome.args);
            bool changed = false;
            for (const auto& key : plan.resolves)
                changed = center_.resolve(key) || changed;
            if (plan.show)
            {
                // WS-264 (c2) y WS-257 (b): la fila roja se apagará sola cuando su plugin o su canal, ya visto el
                // fallo, se quite o se sustituya (y, en carga y catálogo, al recuperarse). Sin sujeto (motor anterior)
                // sólo `plugin.loadFailed` y sólo si su texto trae `plN`. «Visto» vuelve a empezar cada vez que la fila
                // pasa a vigente (otro fallo del mismo plugin).
                std::string tracked = plan.trackedSubject;
                if (tracked.empty() && subject.empty() && outcome.errorCode == "plugin.loadFailed")
                    tracked = pluginIdOfLoadFailedText(
                        outcome.message); // el del motor (es), no `plan.text` (ya puede estar en inglés)
                if (!tracked.empty())
                {
                    const auto* before = center_.find(plan.key);
                    auto& row = subjectRows_[plan.key];
                    row.code = outcome.errorCode;
                    row.subject = tracked;
                    if (before == nullptr || !before->active)
                        row.watch = {};
                }
                centerPut({plan.key,
                           NoticeRank::Engine,
                           plan.warning,
                           plan.text,
                           {},
                           true,
                           plan.affectsSound,
                           plan.sessionScoped});
                changed = true;
            }
            if (changed)
                syncCenter();
            return;
        }
        if (!outcome.message.empty()) // un aviso del motor que el usuario no provocó: a la lista de avisos
            centerPut({"engine.notice." + outcome.errorCode,
                       NoticeRank::Engine,
                       true,
                       composeEngineText(EngineTextKind::Notice, outcome.errorCode, outcome.args, outcome.message),
                       {},
                       true,
                       false,
                       false});
        return;
    }
    // WS-051 (b): el resultado del informe (ruta guardada o motivo del fallo) sale de source.diagnostics() en
    // syncDiagnostics(); aquí se saltaría para no avisar dos veces.
    if (outcome.type == "diagnostics.save" || outcome.type == "diagnostics.report")
        return;
    // WS-334 (2b): el texto del error se compone con `error.args` en el idioma de la interfaz (sólo para mostrarlo);
    // `message` sigue siendo la identidad y el respaldo.
    if (const auto notice = noticeForOutcome(outcome.result, errorTextOf(outcome)))
        showNotice(*notice);
}

void AppShell::showNotice(const ShellNotice& notice, int)
{
    // WS-253 (a): sin cajas flotantes. Lo que el usuario acaba de hacer no se avisa (confirmación: punto único
    // `RackView::confirm`); el rechazo de una orden sale en la línea de motivo de la franja de modos.
    if (notice.kind == NoticeKind::Info)
        rack_->confirm(utf8(notice.text));
    else
        rack_->showReason(utf8(notice.text),
                          notice.kind == NoticeKind::Error ? ReasonKind::Error : ReasonKind::Warning);
}

void AppShell::postAlert(const std::string& key, const std::string& text, const std::string& action, bool affectsSound,
                         bool warning)
{
    centerPut({key, NoticeRank::Engine, warning, text, action, true, affectsSound, false});
    syncCenter();
}

void AppShell::resolveAlert(const std::string& key)
{
    if (center_.resolve(key))
        syncCenter();
}

// ---- Informe de diagnóstico (WS-051 b) ------------------------------------------------------------------------------

void AppShell::syncDiagnostics()
{
    const auto& d = source_.diagnostics();
    if (d.seq == diagnosticsSeen_)
        return;
    diagnosticsSeen_ = d.seq;
    if (d.kind != DiagnosticsState::Kind::Save)
        return;
    if (!d.ok)
    {
        showNotice({NoticeKind::Error, describeDiagnosticsFailure(d)});
        return;
    }
    // WS-253 (a), N2: la única confirmación que se conserva: dice una ruta que no se ve en ningún otro sitio. Va a la
    // lista con «Abrir carpeta».
    reportFolder_ = diagnosticsFolderOf(d.path);
    centerPut({"diagnostics.saved", NoticeRank::Report, false, describeDiagnosticsSaved(d),
               i18n::tr("app.shell.report.openFolder"), true, false, false});
    syncCenter();
}

void AppShell::exportDiagnosticsAs()
{
    if (!onChooseSavePath)
    {
        showNotice({NoticeKind::Warning, i18n::tr("app.shell.report.saveAsUnavailable")});
        return;
    }
    const auto now = juce::Time::getCurrentTime();
    std::tm when{};
    when.tm_year = now.getYear() - 1900;
    when.tm_mon = now.getMonth();
    when.tm_mday = now.getDayOfMonth();
    when.tm_hour = now.getHours();
    when.tm_min = now.getMinutes();
    when.tm_sec = now.getSeconds();
    const auto name = suggestedDiagnosticsFileName(when);
    const auto& dir = settingsInfo_.dataDir;
    const std::string suggested = dir.empty() ? name : dir + "/diagnostics/" + name;
    onChooseSavePath(suggested,
                     [this](const std::string& path)
                     {
                         if (path.empty())
                             return; // cancelado
                         notifyResult(source_.saveDiagnostics(path));
                     });
}

void AppShell::refresh(juce::uint32 nowMs)
{
    const ShellInputs inputs = provider_ ? provider_() : ShellInputs{};
    const auto next = describeShell(inputs);
    if (!sameView(next, view_))
        applyView(next);
    syncKeyMap();
    syncSessionLabel(); // WS-249 (b): el punto «●» sigue a `sessionDirty`, que el estado no avisa por separado
    syncEditorCover();  // CA-b7: por si una capa se cerró por su cuenta
    syncDiagnostics();
    syncEngineNotices(nowMs);
    menuModel_.publishIfChanged(); // WS-276: la barra del sistema de macOS sólo se rehace si se le avisa
    rack_->tickReason(static_cast<std::int64_t>(nowMs)); // WS-253 (a): la línea de motivo se borra sola
    if (pairing_.isVisible())
        refreshPairing(nowMs);
    if (settings_->isVisible())
        settings_->refresh(nowMs);
    if (layerHost_->isOpen())
        layerHost_->tick(static_cast<std::int64_t>(nowMs)); // WS-353 (c)
}

// ---- Avisos que no se van solos: «uno a la vez» (WS-223 c)
// --------------------------------------------------------------

namespace
{
NoticeRank rankOf(EngineNoticeKind kind)
{
    switch (kind)
    {
    case EngineNoticeKind::UiLostGaveUp:
        return NoticeRank::UiGaveUp;
    case EngineNoticeKind::UiLost:
        return NoticeRank::UiLost;
    case EngineNoticeKind::VersionMismatch:
        return NoticeRank::Version;
    case EngineNoticeKind::AdoptedLive:
        return NoticeRank::Adopted;
    case EngineNoticeKind::DataMigration:
        return NoticeRank::Data;
    case EngineNoticeKind::SessionImport:
        return NoticeRank::Import;
    case EngineNoticeKind::SoloCleared:
        return NoticeRank::Listen;
    case EngineNoticeKind::Session:
        return NoticeRank::Session;
    }
    return NoticeRank::Adopted;
}

/// Los avisos del motor y de la interfaz (V1–V4, migración) no son de la sesión: no se van al abrir otra.
bool sessionScopedKind(EngineNoticeKind kind)
{
    switch (kind)
    {
    case EngineNoticeKind::UiLostGaveUp:
    case EngineNoticeKind::UiLost:
    case EngineNoticeKind::VersionMismatch:
    case EngineNoticeKind::AdoptedLive:
    case EngineNoticeKind::DataMigration:
        return false;
    case EngineNoticeKind::SessionImport:
    case EngineNoticeKind::SoloCleared:
    case EngineNoticeKind::Session:
        return true;
    }
    return true;
}
} // namespace

void AppShell::centerUpsert(const EngineNoticePlan& plan)
{
    centerPut({plan.key, rankOf(plan.kind), plan.warning, plan.text, plan.action, plan.actionEnabled, false,
               sessionScopedKind(plan.kind)});
}

void AppShell::centerPut(CenterNotice notice)
{
    // WS-258: reloj lógico. Un aviso que llega DESPUÉS del refresco anterior lleva siempre una marca mayor que la de
    // ese refresco (aunque sea en el mismo milisegundo), y uno que llegó ANTES queda con marca <= la del refresco: así
    // `NoticeCenter::clearSession(keepAfterMs)` separa la sesión nueva de la anterior sin empates de 1 ms.
    // Si el reloj de pared RETROCEDE (cambio de hora), la marca no retrocede respecto al refresco anterior: los avisos
    // nuevos quedan con una marca mayor que la de ese refresco (su hora mostrada es la del último sello +1 ms hasta que
    // el reloj lo alcance) y la lista sigue ordenada por llegada. Es lo elegido: sin hora «hacia atrás» en la lista.
    auto stamp = centerWallMs();
    if (lastCenterSyncMs_ != INT64_MAX)
        stamp = std::max(stamp, lastCenterSyncMs_ + 1);
    lastCenterStampMs_ = std::max(lastCenterStampMs_, stamp);
    center_.upsert(std::move(notice), stamp);
}

std::int64_t AppShell::centerWallMs() const
{
    return centerClockMs ? centerClockMs() : juce::Time::currentTimeMillis();
}

/// WS-253 (a): el indicador único de la barra superior refleja la lista; si la parte «Avisos» está a la vista, lo que
/// llega mientras se mira ya cuenta como visto y las filas se ponen al día.
void AppShell::syncCenter()
{
    const bool listOpen = alertListOpen();
    if (listOpen)
        center_.markAllSeen();
    rack_->setAlerts(center_.state());
    if (listOpen)
        pushAlertRows(false);
    if (!alertPanel_.isOpen())
        return;
    {
        auto rows = detailRows();
        std::string sig;
        for (const auto& r : rows)
            sig += r.label + "\n" + r.text + "\n";
        if (sig != panelSig_)
        {
            panelSig_ = sig;
            alertPanel_.setRows(std::move(rows));
        }
    }
}

/// El resumen de la carga actual (WS-223 b): un aviso más del centro, el de importancia 5.
void AppShell::syncLoadSummary()
{
    const auto& st = source_.state();
    loadTracker_.setSession(st.sessionId, displaySessionName(st.showName, st.sessionPath));
    std::vector<MissingPlugin> missing;
    for (const auto& channel : st.channels)
        for (const auto& slot : channel.slots)
            if (slot.missing)
                missing.push_back({slot.label, slot.format});
    loadTracker_.setMissing(missing);
    if (loadTracker_.serial() != loadSerialHandled_)
    {
        loadSerialHandled_ = loadTracker_.serial();
        // WS-253 (a), N5: la lista guarda lo ocurrido desde que se abrió la sesión. (b): lo que llegó desde el refresco
        // anterior puede ser ya de la sesión nueva (el aviso del motor precede al estado): se conserva.
        center_.clearSession(lastCenterSyncMs_);
    }
    lastCenterSyncMs_ = std::max(centerWallMs(), lastCenterStampMs_); // WS-258: nunca por debajo de lo ya sellado
    const auto text = summaryText(loadTracker_.report());
    if (!text.empty())
        // Un plugin que falta suena en seco: el resumen afecta al sonido y pone el indicador en rojo mientras siga ahí.
        centerPut({"load.summary", NoticeRank::LoadSummary, true, text, i18n::tr("app.shell.loadSummary.details"), true,
                   loadTracker_.report().missing > 0, true});
    else
        center_.remove("load.summary");
}

std::vector<NoticePanelRow> AppShell::alertRows() const
{
    std::vector<NoticePanelRow> rows;
    for (const auto* n : center_.listOrder())
    {
        // La etiqueta es la hora («21:04»): en gris, o en rojo si es un fallo que sigue vigente.
        const auto clock = engineClockText
                               ? engineClockText
                               : std::function<std::string(std::int64_t)>(
                                     [](std::int64_t ms) { return juce::Time(ms).formatted("%H:%M").toStdString(); });
        NoticePanelRow row{n->key,
                           n->atMs > 0 ? clock(n->atMs) : std::string{},
                           n->text,
                           n->action,
                           false,
                           true,
                           n->affectsSound && n->active};
        row.actionEnabled = n->actionEnabled; // «Reiniciar el motor» sale atenuado con SHOW
        if (n->key == "diagnostics.saved")
            row.helpId = "shell.report-folder"; // «Abrir carpeta» del informe guardado
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<NoticePanelRow> AppShell::detailRows() const
{
    std::vector<NoticePanelRow> rows;
    for (const auto& line : loadTracker_.report().lines)
        rows.push_back({{},
                        line.label,
                        line.text,
                        {},
                        false,
                        line.kind == DetailKind::OtherVersion,
                        line.kind == DetailKind::Error});
    return rows;
}

bool AppShell::alertListOpen() const noexcept
{
    return rack_ != nullptr && rack_->cutsPanel().alertsShown();
}

NoticePanel& AppShell::alertsList() noexcept
{
    return rack_->cutsPanel().alertsList();
}

/// Pone las filas de la lista en el panel (si cambiaron desde la última vez, o siempre con `force`).
void AppShell::pushAlertRows(bool force)
{
    auto rows = alertRows();
    std::string sig;
    for (const auto& r : rows)
        sig += r.key + "\n" + r.label + "\n" + r.text + "\n" + r.action + (r.actionEnabled ? "+" : "-") +
               (r.alert ? "!" : "") + "\n";
    if (!force && sig == panelSig_)
        return;
    panelSig_ = sig;
    rack_->setAlertRows(std::move(rows));
}

/// WS-253 (a), ronda 4: una parte del panel de avisos y cortes pasa a verse. Con «Avisos» a la vista, abrirla marca
/// todo como visto (el rojo sigue mientras el fallo siga vigente); con otra parte, la confirmación del reinicio se
/// cancela.
void AppShell::alertsPartShown(bool alerts, const std::string&)
{
    alertsShown_ = alerts;
    if (alerts)
    {
        center_.markAllSeen();
        pushAlertRows(true);
        rack_->setAlerts(center_.state());
    }
    else
    {
        cancelRestartConfirm();
        rack_->setAlerts(center_.state());
    }
    syncEditorCover();
}

/// El panel de avisos y cortes se cerró (Esc, fuera, «Cerrar» o una capa nueva).
void AppShell::alertsPanelClosed()
{
    const bool was = alertsShown_;
    alertsShown_ = false;
    cancelRestartConfirm();
    syncCenter();
    syncEditorCover();
    if (was)
        restoreFocus();
}

void AppShell::openAlertList()
{
    closePalette();
    rack_->openAlertsPart();
}

void AppShell::closeAlertList()
{
    if (alertListOpen())
        rack_->closeCutsPanel();
}

void AppShell::toggleAlertList()
{
    if (alertListOpen())
        closeAlertList();
    else
        openAlertList();
}

/// Los detalles de la carga se cerraron («Cerrar», «✕» o Esc).
void AppShell::alertPanelClosed()
{
    cancelRestartConfirm();
    syncCenter();
    syncEditorCover();
    restoreFocus();
}

/// Cerrar la lista (o dejar pasar 10 s) cancela la confirmación de «Reiniciar el motor»: el aviso vuelve a su texto.
void AppShell::cancelRestartConfirm()
{
    if (!restartConfirming_)
        return;
    restartConfirming_ = false;
    if (center_.contains("engine.version"))
        centerUpsert({EngineNoticeKind::VersionMismatch, "engine.version", true,
                      textVersionMismatch(settingsInfo_.engineVersion, settingsInfo_.appVersion),
                      kActionRestartEngine});
}

void AppShell::openLoadDetails()
{
    const auto& report = loadTracker_.report();
    if (report.lines.empty())
        return;
    rack_->closeCutsPanel();
    closePalette();
    auto rows = detailRows();
    panelSig_.clear();
    for (const auto& r : rows)
        panelSig_ += r.label + "\n" + r.text + "\n";
    alertPanel_.open(NoticePanel::Kind::Details, detailsTitle(report), std::move(rows));
    syncEditorCover();
    layoutAll();
    alertPanel_.focusFirst();
}

void AppShell::syncEngineNotices(juce::uint32 nowMs)
{
    lastRefreshMs_ = nowMs;
    pollRestart(nowMs);
    if (restartConfirming_ && static_cast<std::int32_t>(nowMs - restartConfirmUntilMs_) >= 0)
        cancelRestartConfirm(); // nadie confirmó: el aviso vuelve a su texto de antes
    EngineNoticeInputs in;
    in.connected = linkAlive();
    if (restartConfirming_ && in.connected)
    {
        // SHOW durante los 10 s de la confirmación: «Confirmar reinicio» se atenúa con el mismo motivo.
        const bool show = source_.state().showMode;
        centerPut({"engine.version", NoticeRank::Restart, true,
                   show ? textRestartConfirm() + " " + textLeaveShow() : textRestartConfirm(), kActionConfirmRestart,
                   !show, false, false});
    }
    if (in.connected)
    {
        in.lifecycle = source_.state().lifecycle;
        in.engineVersion = settingsInfo_.engineVersion;
        in.appVersion = settingsInfo_.appVersion;
        in.adopted = engineAdopted_;
        in.restartable = engineRestartable();
        in.showMode = source_.state().showMode;
        in.clockText = engineClockText
                           ? engineClockText
                           : std::function<std::string(std::int64_t)>(
                                 [](std::int64_t ms) { return juce::Time(ms).formatted("%H:%M").toStdString(); });
        for (const auto& plan : planEngineNotices(in, engineNotices_))
            centerUpsert(plan);
        // V4 a la vista: se pone al día (SHOW atenúa el botón; si las versiones ya coinciden, se va).
        if (const auto* v4 = center_.find("engine.version"); v4 != nullptr && v4->rank == NoticeRank::Version)
        {
            if (const auto plan = planVersionNotice(in))
                centerUpsert(*plan);
            else
                center_.remove("engine.version");
        }
        syncLoadSummary();
        syncAudioAlerts();    // WS-253 (b)
        syncPluginAlerts();   // WS-264 (c2)
        syncSessionNotices(); // WS-249 (b)
        // WS-230 (d): una sesión `.wstage` abierta como importación (se avisa una vez por sesión abierta).
        {
            const auto& st = source_.state();
            const auto decision =
                planSessionImportNotice(st.sessionId, st.sessionImportedFrom, st.sessionPath, engineNotices_);
            if (decision.show)
                centerUpsert(*decision.show);
            else if (decision.clear)
                center_.remove(kKeySessionImport);
        }
    }
    syncCenter();
}

void AppShell::syncAudioAlerts()
{
    const auto* lost = center_.find(kKeyDeviceLost);
    const auto* failed = center_.find(kKeyDeviceFailed);
    const auto* missing = center_.find(kKeyDeviceMissing); // WS-253 ronda 5 (C-b4): también tiene apagado
    const bool pending = (lost != nullptr && lost->active) || (failed != nullptr && failed->active) ||
                         (missing != nullptr && missing->active);
    if (!pending)
    {
        audioFaultSeen_ = false;
        return;
    }
    // Sólo se apaga tras haber visto el audio mal: el aviso puede llegar antes que el estado que lo cuenta.
    const auto& io = source_.state().io;
    if (io.engine != EngineState::Running || !io.lastError.empty())
    {
        audioFaultSeen_ = true;
        return;
    }
    if (audioFaultSeen_)
    {
        audioFaultSeen_ = false;
        center_.resolve(kKeyDeviceLost);
        center_.resolve(kKeyDeviceFailed);
        center_.resolve(kKeyDeviceMissing);
    }
}

void AppShell::syncPluginAlerts()
{
    if (subjectRows_.empty())
        return;
    const auto& st = source_.state();
    for (auto it = subjectRows_.begin(); it != subjectRows_.end();)
    {
        const auto& key = it->first;
        auto& row = it->second;
        const auto* notice = center_.find(key);
        if (notice == nullptr) // la fila se fue (otra sesión): ya no hay nada que seguir
        {
            it = subjectRows_.erase(it);
            continue;
        }
        ++it;
        if (!notice->active)
            continue; // una fila ya resuelta no necesita más
        // WS-257 (b), tabla de `EngineAlertsLogic`: «visto» (el fallo a la vista en el estado) y, después, quitado,
        // sustituido o recuperado = resuelto.
        if (advanceSubjectWatch(row.watch, row.code, st, row.subject))
            center_.resolve(key);
    }
}

void AppShell::onCenterAction(const std::string& key)
{
    if (key.rfind("ext:", 0) == 0) // WS-269 (d2b): el botón de un aviso de una extensión
    {
        const auto action = extAlertActions_.find(key);
        if (action == extAlertActions_.end())
            return;
        // Copias: la acción puede quitar o sustituir este mismo aviso (y con él su entrada del mapa).
        const auto extensionId = action->second.first;
        const auto actionId = action->second.second;
        if (auto* extension = rack_->extensions().find(extensionId))
            extension->runAction(actionId, *this);
        return;
    }
    if (key == "load.summary") // «Ver detalles» (WS-223 b)
    {
        openLoadDetails();
        return;
    }
    if (key == "session.recovered") // WS-249 (b), S5: «Volver a la versión guardada» (pide confirmación)
    {
        if (const auto* n = center_.find(key); n != nullptr && n->actionEnabled)
        {
            closeAlertList(); // la pregunta de confirmación se abre sola encima: la lista no se queda debajo
            sessionRequest(SessionRequestKind::Revert);
        }
        return;
    }
    if (key == listen::kSoloClearedKey) // WS-252 (c): «Canales › Dispositivo»
    {
        closeAlertList(); // va al sitio donde se elige la escucha: la lista se cierra (la entrada se queda en el
                          // historial)
        rack_->runAction("view:io");
        return;
    }
    if (key == "diagnostics.saved") // WS-051 (b): «Abrir carpeta» del informe guardado (sólo desde un clic real)
    {
        if (onOpenFolder && !reportFolder_.empty())
            onOpenFolder(reportFolder_);
        return;
    }
    if (key == "ui.loss") // V3: el botón del informe de diagnóstico de siempre (WS-051)
    {
        notifyResult(source_.saveDiagnostics(std::nullopt));
        return;
    }
    if (key != "engine.version") // V4
        return;
    if (const auto* v4 = center_.find(key); v4 == nullptr || !v4->actionEnabled)
        return; // atenuado (SHOW) o ya no está
    if (restartPhase_ != RestartPhase::Idle)
        return; // ya está reiniciando: el doble toque no lanza dos reinicios
    if (!restartConfirming_)
    {
        // Primer toque: si no se puede reiniciar, se dice por qué; si no, pide confirmación (corta el audio) y,
        // mientras dura, sustituye al aviso visible.
        if (const auto reason = restartBlockedReason(); !reason.empty())
        {
            showNotice({NoticeKind::Error, reason});
            return;
        }
        restartConfirming_ = true;
        restartConfirmUntilMs_ = lastRefreshMs_ + 10000;
        centerPut({"engine.version", NoticeRank::Restart, true, textRestartConfirm(), kActionConfirmRestart, true,
                   false, false});
        syncCenter();
        return;
    }
    startRestart();
}

bool AppShell::engineRestartable() const
{
    // Sólo se reinicia el motor de la aplicación (lanzado por ella o adoptado con rol `engine`): nunca uno
    // independiente.
    const auto& role = source_.state().lifecycle.role;
    return decideOwnership(!engineAdopted_, role.empty() ? std::nullopt : std::optional<std::string>(role)) !=
           EngineOwnership::Foreign;
}

std::string AppShell::restartBlockedReason() const
{
    const auto& st = source_.state();
    if (!engineRestartable())
        return i18n::tr("app.shell.restart.foreign");
    if (st.showMode)
        return textLeaveShow();
    // Nunca se pierden cambios: con la sesión sin guardar y sin poder guardarla (sin nombre o de una versión más nueva)
    // el reinicio no procede; si se puede guardar, lo guarda el propio cierre del motor y un fallo lo aborta.
    if (st.sessionDirty && (st.sessionPath.empty() || st.sessionReadOnly))
        return textUnsavedChanges();
    return {};
}

/// Segundo toque: el reinicio empieza y la ventana sigue viva (el cierre se pide en un hilo; lo demás va por
/// `pollRestart`).
void AppShell::startRestart()
{
    restartConfirming_ = false;
    if (const auto reason = restartBlockedReason(); !reason.empty())
    {
        // Entre los dos toques cambió algo (SHOW, cambios sin guardar): no se reinicia y V4 vuelve a su sitio.
        engineNotices_.versionsShown.clear();
        center_.remove("engine.version");
        syncCenter();
        showNotice({NoticeKind::Error, reason});
        return;
    }
    if (!makeRestartSteps)
    {
        center_.remove("engine.version");
        syncCenter();
        return;
    }
    restartWasDirty_ = source_.state().sessionDirty;
    restartLate_ = false;
    restartPhase_ = RestartPhase::Stopping;
    restartSawDown_ = false;
    centerPut({"engine.version", NoticeRank::Restart, true, textRestarting(), {}, true, false, false});
    syncCenter();
    restart_.start(makeRestartSteps(), restartOptions, lastRefreshMs_);
}

void AppShell::failRestart(const std::string& text)
{
    restartPhase_ = RestartPhase::Idle;
    // El motor no ha vuelto a arrancar: no hay audio hasta que se relance. Rojo mientras siga así.
    centerPut({"engine.version", NoticeRank::Restart, true, text, {}, true, true, false});
    syncCenter();
}

void AppShell::pollRestart(juce::uint32 nowMs)
{
    if (restartLate_ && restartPhase_ == RestartPhase::Idle)
    {
        // El motor contestó DESPUÉS del plazo («no contestó»): si en realidad se paró, el aviso dice lo que pasa de
        // verdad (no ha vuelto a arrancar); si se negó, el motor sigue y nada cambia.
        if (const auto late = restart_.lateReply())
        {
            restartLate_ = false;
            if (*late == ShutdownReply::Stopped)
                failRestart(textRestartFailed());
        }
    }
    if (restartPhase_ == RestartPhase::Idle)
        return;
    if (!linkAlive())
        restartSawDown_ = true;
    if (restartPhase_ == RestartPhase::Stopping)
    {
        const auto report = restart_.poll(nowMs);
        if (!report)
            return;
        switch (report->outcome)
        {
        case RestartOutcome::Restarted:
            restartPhase_ = RestartPhase::Starting;
            restartDeadlineMs_ = nowMs + static_cast<juce::uint32>(restartOptions.waitReconnect.count());
            break;
        case RestartOutcome::ShutdownFailed: // el motor sigue sonando como estaba: V4 vuelve a su sitio
            restartPhase_ = RestartPhase::Idle;
            center_.remove("engine.version");
            engineNotices_.versionsShown.clear();
            syncCenter();
            if (report->reply == ShutdownReply::Kept) // otra ventana usa el motor: no se reinicia nada
                showNotice({NoticeKind::Error, textOtherWindow()});
            else if (restartWasDirty_) // había cambios y el guardado falló: el motor no se paró
                showNotice({NoticeKind::Error, textUnsavedChanges()});
            else
                showNotice({NoticeKind::Error,
                            i18n::tr("app.shell.restart.failed", {{"reason", describeRestartFailure(*report)}})});
            restartLate_ = report->error == "no-answer";
            break;
        case RestartOutcome::StillRunning:
        case RestartOutcome::LaunchFailed:
            failRestart(textRestartFailed());
            break;
        }
        return;
    }
    // Starting: el motor nuevo ya está lanzado; hecho cuando la ventana vio caer el viejo y vuelve a verse un motor.
    if (restartSawDown_ && linkAlive())
    {
        restartPhase_ = RestartPhase::Idle;
        center_.remove("engine.version");
        syncCenter();
    }
    else if (static_cast<std::int32_t>(nowMs - restartDeadlineMs_) >= 0)
        failRestart(textRestartFailed());
}

// ---- Ajustes (WS-061) -----------------------------------------------------------------------------------------------

void AppShell::syncEditorCover()
{
    const bool alertsList = alertListOpen();
    const bool covered = settings_->isVisible() || layerHost_->isVisible() || palette_.isOpen() ||
                         pairing_.isVisible() || closePanel_.isVisible() || alertPanel_.isOpen() || alertsList;
    rack_->setEditorCovered(covered);
    // WS-128: las flotantes cuya ventana solapa la capa se ocultan mientras dure (las demás no cambian)
    std::optional<juce::Rectangle<int>> layer;
    const auto add = [&layer](const juce::Rectangle<int>& r) { layer = layer.has_value() ? layer->getUnion(r) : r; };
    if (settings_->isVisible())
        add(settings_->getScreenBounds());
    if (layerHost_->isVisible())
        add(layerHost_->getScreenBounds());
    if (palette_.isOpen())
        add(palette_.localAreaToGlobal(palette_.box()));
    if (pairing_.isVisible())
        add(pairing_.getScreenBounds());
    if (closePanel_.isVisible())
        add(closePanel_.getScreenBounds());
    if (alertPanel_.isOpen()) // los detalles de la carga tapan la ventana entera
        add(alertPanel_.getScreenBounds());
    if (alertsList) // la parte «Avisos» sólo tapa su tarjeta: las ventanas flotantes que no la solapan no se ocultan
        add(rack_->cutsPanel().localAreaToGlobal(rack_->cutsPanel().cardBounds()));
    rack_->floatingEditors().setCover(layer);
}

void AppShell::openSettings(SettingsSection section)
{
    if (!view_.showRack)
        return;              // sin estado del motor no hay nada que ajustar
    rack_->closeCutsPanel(); // WS-153 (c)
    closePalette();
    closeLayer();                                                               // WS-353 (c): una sola capa a la vez
    settings_->setPluginFolders(rack_->libraryPrefs(), rack_->pluginLibrary()); // WS-087
    settings_->setTemplates(rack_->templateStore());                            // WS-083
    settings_->setSection(section);
    settings_->setVisible(true);
    rack_->setSettingsOpen(true); // WS-114 (b): resalta el icono de Ajustes en la franja
    syncEditorCover();            // CA-b7: el editor del panel se oculta antes de dibujar Ajustes
    layoutAll();
    settings_->refresh(juce::Time::getMillisecondCounter());
    if (isShowing())
        settings_->grabKeyboardFocus();
    keepHelpFocus();
}

void AppShell::closeSettings()
{
    settings_->setVisible(false);
    rack_->setSettingsOpen(false);
    layoutAll(); // el hueco del panel pudo cambiar (densidad, texto, tema) con Ajustes abierta
    syncEditorCover();
    restoreFocus();
}

void AppShell::setSettingsInfo(const SettingsInfo& info)
{
    settingsInfo_ = info;
    settings_->setInfo(info);
    if (settings_->isVisible())
        settings_->refresh(juce::Time::getMillisecondCounter());
}

void AppShell::applyAppearance(Appearance appearance)
{
    // WS-180 (e): el repintado completo de sendLookAndFeelChange() sólo hace falta si cambia el tema o la densidad
    const bool styleChanged = options_.density != appearance.density || options_.theme != appearance.theme;
    options_.density = appearance.density;
    options_.theme = appearance.theme;
    options_.textScale = appearance.textScale;
    options_.showThumbnails = appearance.showThumbnails; // WS-073
    setCurrentTextScale(appearance.textScale);           // WS-085: antes de reconstruir estilos y layouts
    theme_ = Theme(appearance.theme);
    laf_.setStyle(theme_, appearance.density); // WS-180 (e)
    if (styleChanged)
        sendLookAndFeelChange(); // WS-180 (e): todos los hijos (también los anidados) releen la LookAndFeel
    rack_->setShowThumbnails(appearance.showThumbnails); // WS-073
    options_.reduceMotion = appearance.reduceMotion;     // WS-093
    rack_->setReduceMotion(appearance.reduceMotion);
    options_.compactModeBar = appearance.compactModeBar; // WS-114 (b)
    rack_->setCompactModeBar(appearance.compactModeBar);
    rack_->setDensity(appearance.density);
    rack_->setThemeMode(appearance.theme);
    palette_.setStyle(theme_, appearance.density);
    pairing_.setStyle(theme_, appearance.density);
    layerHost_->setStyle(theme_.mode(), appearance.density, appearance.textScale); // WS-353 (c)
    closePanel_.setStyle(theme_, appearance.density);
    alertPanel_.setStyle(theme_.mode(), appearance.density, appearance.textScale);
    for (auto* m : {&banner_, &panel_})
        m->setStyle(theme_, appearance.density);
    action_.setStyle(theme_, appearance.density);
    settings_->setAppearance(appearance);
    settings_->setStyle(theme_, appearance.density);
    applyHelpStyle(); // WS-160
    layoutAll();
    repaint();
}

// ---- Emparejar tablets (WS-037 b) ----------------------------------------------------------------------------------

void AppShell::setPairingTokenProvider(std::function<std::string()> provider)
{
    pairingTokenProvider_ = std::move(provider);
}

void AppShell::openPairing()
{
    if (!view_.showRack)
        return;              // sin estado del motor no hay red que enseñar
    rack_->closeCutsPanel(); // WS-153 (c)
    closePalette();
    pairingSelected_ = 0;
    pairingReveal_ = false;
    pairingToken_.clear();
    pairingTokenReadMs_ = 0;
    pairing_.setVisible(true);
    syncEditorCover();
    layoutAll();
    refreshPairing(juce::Time::getMillisecondCounter());
    if (isShowing())
        pairing_.grabKeyboardFocus();
    keepHelpFocus();
}

void AppShell::closePairing()
{
    pairing_.setVisible(false);
    syncEditorCover();
    pairingReveal_ = false;
    pairingToken_.clear(); // la llave no se queda en memoria de la ventana más de lo necesario
    pairingSelected_ = 0;
    restoreFocus();
}

void AppShell::refreshPairing(juce::uint32 nowMs)
{
    if (pairingTokenProvider_ && (pairingToken_.empty() || nowMs - pairingTokenReadMs_ > 2000))
    {
        pairingToken_ = pairingTokenProvider_();
        pairingTokenReadMs_ = nowMs;
    }
    const auto& st = source_.state();
    PairingInputs in;
    in.linked = linkAlive();
    in.lan = st.network.lan;
    in.port = st.network.port;
    in.addresses = st.network.addresses;
    in.token = pairingToken_;
    in.selected = pairingSelected_;
    in.revealToken = pairingReveal_;
    in.remotesUsed = st.usage.remoteClients.used;
    in.remotesMax = st.usage.remoteClients.max == EditionLimits::kUnlimited ? -1 : st.usage.remoteClients.max;
    pairing_.setView(describePairing(in));
}

void AppShell::applyView(const ShellView& view)
{
    view_ = view;
    if (!view.showRack)
        rack_->setHelpMode(false); // WS-160 (H1): sin Rack no hay «?» ni PÁNICO: el modo ayuda se apaga solo
    rack_->setVisible(view.showRack);
    const auto title = utf8(view.title);
    const auto detail = utf8(view.detail);
    banner_.set(view.kind, title, detail);
    panel_.set(view.kind, title, detail);
    banner_.setVisible(view.showBanner);
    panel_.setVisible(view.showPanel);
    action_.setText(utf8(view.actionLabel));
    action_.setVisible(!view.actionLabel.empty() && (view.showBanner || view.showPanel));
    layoutAll();
}

void AppShell::paint(juce::Graphics& g)
{
    g.fillAll(theme_.background());
}

void AppShell::resized()
{
    layoutAll();
}

void AppShell::layoutAll()
{
    const auto m = metricsFor(options_.density);
    auto area = getLocalBounds();
    const int bannerHeight = m.controlHeight + m.gap;

    // WS-249 (b): la barra de menús va encima de todo (también de la franja de conexión).
    const int menuH = menuBarHeight();
    menuBar_->setVisible(menuH > 0);
    if (menuH > 0)
        menuBar_->setBounds(area.removeFromTop(menuH));

    if (view_.showBanner)
    {
        auto strip = area.removeFromTop(bannerHeight);
        banner_.setBounds(strip);
        if (action_.isVisible())
        {
            const int w = juce::jmax(action_.idealWidth(), 140);
            action_.setBounds(strip.removeFromRight(w + m.margin).withTrimmedRight(m.margin).reduced(0, m.gap / 2));
            banner_.setActionReserve(w + 2 * m.margin);
        }
        else
        {
            banner_.setActionReserve(0);
        }
    }
    rack_->setBounds(area);

    if (view_.showPanel)
    {
        panel_.setBounds(getLocalBounds());
        if (action_.isVisible())
        {
            const int w = juce::jmax(action_.idealWidth(), 200);
            action_.setBounds(juce::Rectangle<int>(w, m.controlHeight)
                                  .withCentre({getWidth() / 2, getHeight() / 2 + m.controlHeight * 2}));
        }
    }

    action_.toFront(false);
    // WS-050 (b): Ajustes deja visible la barra superior, donde vive el botón de pánico. WS-114 (b): y la franja de
    // modos, para cambiar de modo (que cierra Ajustes) sin salir antes.
    const auto belowTopBar =
        getLocalBounds().withTrimmedTop(menuH + (view_.showBanner ? bannerHeight : 0) +
                                        RackTopBar::preferredHeight(options_.density) + rack_->modeBarHeight());
    settings_->setBounds(belowTopBar);
    settings_->toFront(false);
    layerHost_->setBounds(belowTopBar); // WS-353 (c)
    layerHost_->toFront(false);
    palette_.setBounds(getLocalBounds());
    palette_.toFront(false);
    pairing_.setBounds(getLocalBounds());
    pairing_.toFront(false);
    alertPanel_.setBounds(getLocalBounds());
    alertPanel_.toFront(false);
    closePanel_.setBounds(getLocalBounds());
    closePanel_.toFront(false);
    // WS-160 (H2): PÁNICO funciona siempre: los velos (paleta, emparejado, cierre) lo dejan libre y sin oscurecer
    juce::Rectangle<int> panicHole;
    if (auto& panic = rack_->topBar().panicButton(); rack_->isVisible() && panic.isVisible())
        panicHole = getLocalArea(panic.getParentComponent(), panic.getBounds());
    palette_.setPassHole(panicHole);
    pairing_.setPassHole(panicHole);
    closePanel_.setPassHole(panicHole);
    alertPanel_.setPassHole(panicHole);
    // WS-160: la capa de ayuda va por encima de todas las demás (modo ayuda) y se recoloca con la ventana
    shellHelp_.rootResized();
    if (shellHelp_.isVisible())
        shellHelp_.toFront(false);
}

// ---- Teclado y paleta de comandos (WS-059) -------------------------------------------------------------------------

void AppShell::setTextFocusProbe(std::function<bool()> probe)
{
    textFocusProbe_ = std::move(probe);
}

bool AppShell::linkAlive() const
{
    const ShellInputs inputs = provider_ ? provider_() : ShellInputs{};
    return inputs.hasState && inputs.connection == ConnectionStatus::Connected;
}

bool AppShell::showMode() const
{
    return source_.state().showMode;
}

void AppShell::copyToClipboard(const std::string& utf8, const std::string& statusText)
{
    juce::SystemClipboard::copyTextToClipboard(juce::String::fromUTF8(utf8.c_str()));
    rack_->announce(juce::String::fromUTF8(statusText.c_str()));
}

void AppShell::openLayer(std::string_view layerId)
{
    if (!view_.showRack)
        return; // sin estado del motor no hay nada que enseñar
    for (auto& resolved : rack_->extensions().layers())
    {
        if (resolved.contribution.id != layerId)
            continue;
        if (source_.state().showMode && !resolved.contribution.readOnlyInShow)
        {
            showNotice({NoticeKind::Warning, i18n::tr("app.layer.blockedInShow")});
            return;
        }
        if (layerHost_->isOpen() && layerHost_->layerId() == layerId)
        {
            if (isShowing())
                layerHost_->grabKeyboardFocus();
            return;
        }
        // Primero se abre (sustituye a la capa anterior, si la hay): si no se puede, Ajustes, el panel de cortes y la
        // paleta quedan como estaban.
        if (!layerHost_->open(resolved, *this))
            return;
        if (settings_->isVisible())
            closeSettings();
        rack_->closeCutsPanel();
        closePalette();
        syncEditorCover();
        layoutAll();
        if (isShowing())
            layerHost_->grabKeyboardFocus();
        keepHelpFocus();
        return;
    }
}

void AppShell::closeLayer()
{
    if (!layerHost_->isOpen())
        return;
    layerHost_->close();
    layoutAll();
    syncEditorCover();
    restoreFocus();
}

void AppShell::refreshLayer()
{
    if (!layerHost_->isOpen())
        return;
    for (auto& resolved : rack_->extensions().layers())
        if (resolved.contribution.id == layerHost_->layerId())
        {
            layerHost_->setAvailability(resolved, *this);
            return;
        }
    // La capa ya no existe en el registro: se cierra. Una extensión que pasa a `Hidden` EN CALIENTE no llega aquí: el
    // registro la trata como `Locked` y su capa sigue abierta con la tarjeta de bloqueo.
    closeLayer();
}

void AppShell::goToChannel(std::string_view channelId)
{
    const auto parsed = parseChannelId(channelId);
    if (!parsed)
        return;
    const auto& channels = source_.state().channels;
    if (std::none_of(channels.begin(), channels.end(), [&](const ChannelView& c) { return c.id == *parsed; }))
        return;
    closeLayer();
    if (settings_->isVisible())
        closeSettings();
    rack_->closeCutsPanel();
    rack_->openChannelPanel(*parsed);
}

void AppShell::openCutsPanel(std::string_view tabId)
{
    rack_->openCutsPanelOn(tabId);
}

void AppShell::openSettings(std::string_view sectionId)
{
    openSettings();
    if (settings_->isVisible())                           // sin estado del motor `openSettings()` no abre nada
        (void)settings_->showExtensionSection(sectionId); // un id que no existe deja Ajustes como siempre
}

// ---- WS-269 (d2b): lo que la ventana presta a las extensiones
// ---------------------------------------------------------

void AppShell::postAlert(const ext::ExtensionAlert& alert)
{
    const auto key = "ext:" + alert.extensionId + ":" + alert.key;
    if (alert.actionLabel.empty())
        extAlertActions_.erase(key);
    else
        extAlertActions_[key] = {alert.extensionId, alert.actionId};
    // Ámbar (nunca afecta al sonido, así que nunca rojo) y no es de la sesión.
    centerPut({key, NoticeRank::Engine, true, alert.text, alert.actionLabel, true, false, false});
    syncCenter();
}

void AppShell::removeAlert(std::string_view extensionId, std::string_view key)
{
    const auto full = "ext:" + std::string(extensionId) + ":" + std::string(key);
    extAlertActions_.erase(full);
    if (center_.remove(full))
        syncCenter();
}

std::string AppShell::engineRestartBlockedReason() const
{
    if (auto reason = restartBlockedReason(); !reason.empty())
        return reason; // el mismo texto que el aviso V4
    if (restartPhase_ != RestartPhase::Idle)
        return textRestarting();
    if (!makeRestartSteps)
        return i18n::tr("app.shell.restart.unavailable");
    return {};
}

std::string AppShell::requestEngineRestart()
{
    if (auto reason = engineRestartBlockedReason(); !reason.empty())
        return reason;
    startRestart(); // sin la pregunta: quien llama ya avisó del corte
    return {};
}

bool AppShell::chooseFileToOpen(std::string title, std::string patterns,
                                std::function<void(const std::filesystem::path&)> chosen)
{
    if (!onChooseOpenFile)
        return false;
    auto once = std::make_shared<bool>(false);
    onChooseOpenFile(title, patterns,
                     [chosen = std::move(chosen), once](const std::string& path)
                     {
                         if (*once)
                             return; // `chosen` se llama una sola vez
                         *once = true;
                         if (chosen)
                             chosen(std::filesystem::path(std::u8string(path.begin(), path.end())));
                     });
    return true;
}

void AppShell::refreshExtensionSections()
{
    std::vector<SettingsExtSection> sections;
    for (auto& resolved : rack_->extensions().settingsSections())
    {
        SettingsExtSection section;
        section.id = resolved.contribution.id;
        section.title = resolved.contribution.title;
        section.helpId = resolved.contribution.helpId;
        section.locked = resolved.availability == ext::Availability::Locked;
        section.create = [create = resolved.contribution.create,
                          this](bool editable) -> std::unique_ptr<ext::ExtensionView>
        { return create ? create(*this, editable) : nullptr; };
        sections.push_back(std::move(section));
    }
    settings_->setExtensionSections(std::move(sections));
}

std::filesystem::path AppShell::userDataDirectory() const
{
    return options_.uiPrefsDir;
}

KeyContext AppShell::keyContext() const
{
    KeyContext ctx;
    const auto& st = source_.state();
    ctx.showMode = st.showMode;
    ctx.connected = linkAlive();
    ctx.hasSnapshots = !st.snapshots.empty();
    if (textFocusProbe_)
        ctx.textFocus = textFocusProbe_();
    else
        ctx.textFocus =
            dynamic_cast<juce::TextInputTarget*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr;
    return ctx;
}

void AppShell::syncKeyMap()
{
    // Los `keyTrigger` viven en la sesión: el mapa se reconstruye sólo cuando cambian y un conflicto se avisa una vez.
    const auto& snapshots = source_.state().snapshots;
    std::string signature;
    for (const auto& sn : snapshots)
        signature += std::to_string(sn.id.value) + '|' + sn.name + '|' + sn.keyTrigger + '\n';
    if (signature == keySignature_)
        return;
    keySignature_ = signature;
    std::vector<SnapshotKey> keys;
    for (const auto& sn : snapshots)
        keys.push_back({sn.id, sn.name, sn.keyTrigger});
    keyMap_ = KeyMap::defaults();
    keyMap_.setSnapshotKeys(keys);
    const auto warning = keyMap_.warningText();
    if (!warning.empty() && warning != announcedKeyWarning_)
    {
        // WS-249 (b), S4: un cue que pierde su tecla por una reservada (Ctrl+N, Ctrl+O, Ctrl+Mayús+S…) lo avisa el
        // mecanismo persistente: es algo que el usuario no provocó y que no debe perderse en 8 s.
        if (keyMap_.hasReservedRejection())
        {
            centerUpsert({EngineNoticeKind::Session, "keys.reserved", true, warning, {}, true});
            syncCenter();
        }
        else
        {
            // Dos cues con la misma tecla: algo que el usuario no ha provocado ahora y conviene saber: a la lista.
            centerPut({"keys.conflict", NoticeRank::Session, true, warning, {}, true, false, true});
            syncCenter();
        }
    }
    if (warning.empty() && (center_.contains("keys.reserved") || center_.contains("keys.conflict")))
    {
        center_.remove("keys.reserved");
        center_.remove("keys.conflict");
        syncCenter();
    }
    announcedKeyWarning_ = warning;
}

void AppShell::openPalette()
{
    if (!view_.showRack)
        return;              // sin estado no hay nada que listar
    rack_->closeCutsPanel(); // WS-153 (c): la paleta (por botón o por atajo) cierra el panel de cortes
    syncKeyMap();
    const bool mac = (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
    palette_.open(buildPaletteCommands(source_.state(), linkAlive(), keyMap_, mac, rack_->floatingCount(),
                                       !loadTracker_.report().lines.empty(),
                                       rack_->extensions().paletteCommands(linkAlive(), source_.state().showMode),
                                       sessionFlowBusy && sessionFlowBusy()));
    syncEditorCover();
    layoutAll();
    keepHelpFocus();
}

void AppShell::closePalette()
{
    palette_.close();
    syncEditorCover();
}

void AppShell::restoreFocus()
{
    if (isShowing())
        grabKeyboardFocus();
}

void AppShell::restoreLayerFocus()
{
    if (!isShowing())
        return;
    if (closePanel_.isVisible())
        closePanel_.grabKeyboardFocus();
    else if (alertPanel_.isOpen())
        alertPanel_.focusFirst();
    else if (pairing_.isVisible())
        pairing_.grabKeyboardFocus();
    else if (palette_.isOpen())
        palette_.searchBox().grabKeyboardFocus();
    else if (settings_->isVisible())
        settings_->grabKeyboardFocus();
    else
        grabKeyboardFocus();
}

void AppShell::keepHelpFocus()
{
    if (rack_->helpMode() && shellHelp_.isVisible() && isShowing())
        shellHelp_.grabKeyboardFocus();
}

void AppShell::notifyResult(CommandResult result)
{
    if (const auto notice = noticeForOutcome(result, {}))
        showNotice(*notice);
}

void AppShell::runPaletteCommand(const PaletteCommand& command)
{
    switch (command.action)
    {
    case PaletteAction::ShowRack: // WS-114 (b): los modos van por `showMode` (cierra la capa y Ajustes)
        rack_->showMode(Mode::Rack);
        break;
    case PaletteAction::ShowChain:
        rack_->showMode(Mode::Chain);
        break;
    case PaletteAction::ShowCues:
        rack_->showMode(Mode::Cues);
        break;
    case PaletteAction::ShowIo: // WS-114 (c): Canales › Dispositivo (la antigua pantalla I/O)
        rack_->showView(RackView::MainView::Io);
        break;
    case PaletteAction::ShowChannels: // WS-114 (c)
        rack_->showMode(Mode::Channels);
        break;
    case PaletteAction::ShowPlugins:
        rack_->showView(RackView::MainView::Plugins);
        break;
    case PaletteAction::ShowMapping: // WS-114 (d)
        rack_->showMode(Mode::Mapping);
        break;
    case PaletteAction::CloseFloating: // WS-113
        rack_->closeAllFloatingWindows();
        break;
    case PaletteAction::EnableShowMode:
        notifyResult(source_.setShowMode(true));
        break;
    case PaletteAction::SaveSession:
        if (onSaveRequested)
            onSaveRequested();
        break;
    case PaletteAction::NewSession: // WS-249 (b)
        sessionRequest(SessionRequestKind::New);
        break;
    case PaletteAction::OpenSession:
        sessionRequest(SessionRequestKind::Open);
        break;
    case PaletteAction::OpenRecentSession:
        sessionRequest(SessionRequestKind::OpenPath, command.path);
        break;
    case PaletteAction::SaveSessionAs:
        sessionRequest(SessionRequestKind::SaveAs);
        break;
    case PaletteAction::RevertSession:
        sessionRequest(SessionRequestKind::Revert);
        break;
    case PaletteAction::SnapshotPrevious:
        notifyResult(source_.stepSnapshot(-1));
        break;
    case PaletteAction::SnapshotNext:
        notifyResult(source_.stepSnapshot(1));
        break;
    case PaletteAction::RecallSnapshot:
    {
        const auto result = source_.recallSnapshot(command.snapshot);
        notifyResult(result);
        if (result == CommandResult::Ok)
            for (const auto& sn : source_.state().snapshots)
                if (sn.id == command.snapshot)
                    rack_->announce(tr("app.shell.cue.announce", {{"name", sn.name}}));
        break;
    }
    case PaletteAction::GoToChannel:
        rack_->revealChannel(command.channel);
        break;
    case PaletteAction::PairTablet:
        openPairing();
        break;
    case PaletteAction::OpenSettings:
        openSettings();
        break;
    case PaletteAction::Extension: // WS-190 (b): entrada aportada por una extensión (en la Pro, «Procesos del equipo»)
        (void)rack_->extensions().runPaletteCommand(command.extensionId, *this);
        break;
    case PaletteAction::OpenLoadNotices: // WS-223 (b): los detalles de la carga de la sesión actual
        openLoadDetails();
        break;
    case PaletteAction::PanicOn: // WS-050 (b): también en SHOW; abrir la paleta y elegirlo ya es una acción deliberada
    case PaletteAction::PanicOff:
        panicGate_.reset();
        if (command.action == PaletteAction::PanicOn)
            rack_->setHelpMode(false); // WS-160: activar el pánico saca del modo ayuda, como su botón
        notifyResult(source_.setPanic(command.action == PaletteAction::PanicOn));
        break;
    }
}

void AppShell::runPanicKey()
{
    // WS-050 (b): encender es una pulsación; apagar exige repetirla (PanicKeyGate) para no desactivarlo por error.
    const bool mac = (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
    switch (panicGate_.press(source_.state().panic.on, steadyNowMs()))
    {
    case PanicKeyGate::Outcome::TurnOn:
        rack_->setHelpMode(false); // WS-160: activar el pánico saca del modo ayuda, como su botón
        notifyResult(source_.setPanic(true));
        break;
    case PanicKeyGate::Outcome::Arm:
        // Pista del gesto (no un fallo): la línea de motivo, mientras dura.
        rack_->showReason(tr("app.shell.panic.armHint", {{"key", menuShortcutLabel(keyMap_.panicChord(), mac)}}),
                          ReasonKind::Hint);
        break;
    case PanicKeyGate::Outcome::TurnOff:
        notifyResult(source_.setPanic(false));
        break;
    }
}

void AppShell::runKeyAction(const KeyResolution& r)
{
    switch (r.action)
    {
    case KeyAction::SnapshotPrevious:
        runPaletteCommand({PaletteAction::SnapshotPrevious, {}, {}, {}, {}});
        break;
    case KeyAction::SnapshotNext:
        runPaletteCommand({PaletteAction::SnapshotNext, {}, {}, {}, {}});
        break;
    case KeyAction::RecallSnapshot:
        runPaletteCommand({PaletteAction::RecallSnapshot, {}, {}, r.snapshot, {}});
        break;
    case KeyAction::OpenPalette:
        openPalette();
        break;
    case KeyAction::SaveSession:
        runPaletteCommand({PaletteAction::SaveSession, {}, {}, {}, {}});
        break;
    case KeyAction::ShowRack:
        runPaletteCommand({PaletteAction::ShowRack, {}, {}, {}, {}});
        break;
    case KeyAction::ShowChain:
        runPaletteCommand({PaletteAction::ShowChain, {}, {}, {}, {}});
        break;
    case KeyAction::ShowCues:
        runPaletteCommand({PaletteAction::ShowCues, {}, {}, {}, {}});
        break;
    case KeyAction::ShowIo:
        runPaletteCommand({PaletteAction::ShowIo, {}, {}, {}, {}});
        break;
    case KeyAction::ShowChannels: // WS-114 (b)/(c): modo Canales (tecla 4)
        rack_->showMode(Mode::Channels);
        break;
    case KeyAction::ShowMapping: // WS-114 (d)
        rack_->showMode(Mode::Mapping);
        break;
    case KeyAction::OpenSettings: // Ctrl/Cmd+,
        openSettings();
        break;
    case KeyAction::NewSession: // WS-249 (b), S4
        sessionRequest(SessionRequestKind::New);
        break;
    case KeyAction::OpenSession:
        sessionRequest(SessionRequestKind::Open);
        break;
    case KeyAction::SaveSessionAs:
        sessionRequest(SessionRequestKind::SaveAs);
        break;
    case KeyAction::Panic:
        runPanicKey();
        break;
    case KeyAction::Escape:
    case KeyAction::None:
        break;
    }
}

bool AppShell::tryPanicKey(const juce::KeyPress& key)
{
    // WS-050 (b): el atajo del pánico vale en cualquier pantalla (también Ajustes, el emparejamiento, la paleta y el
    // diálogo de cierre). WS-160 (H2): se atiende antes que cualquier capa.
    if (!view_.showRack)
        return false;
    syncKeyMap();
    const auto panic = keyMap_.resolve(chordFromKeyPress(key), keyContext());
    if (panic.action != KeyAction::Panic)
        return false;
    if (panic.run())
        runPanicKey();
    else
        showNotice({NoticeKind::Warning, i18n::tr("app.shell.blocked.link")});
    return true;
}

bool AppShell::keyPressed(const juce::KeyPress& key)
{
    // WS-154/WS-160: Esc sale del modo ayuda, también con una capa abierta (la ayuda ya funciona en todas)
    if (key == juce::KeyPress::escapeKey && rack_->helpMode())
    {
        rack_->setHelpMode(false);
        return true;
    }
    // WS-160 (H6): en modo ayuda Intro, Espacio y Tab no ejecutan nada
    if (rack_->helpMode() &&
        (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey || key == juce::KeyPress::tabKey))
        return true;
    // WS-153 (c): sin modo ayuda, Esc cierra el panel de cortes aunque el foco no esté en él (primero el modo ayuda)
    if (key == juce::KeyPress::escapeKey && rack_->cutsPanel().isOpen())
    {
        rack_->closeCutsPanel();
        return true;
    }
    if (tryPanicKey(key))
        return true;
    // Confirmando el cierre, el panel se queda con todo el teclado (Esc = Cancelar si lo ofrece).
    if (closePanel_.isVisible())
        return closePanel_.keyPressed(key);
    if (alertPanel_.isOpen()) // la lista de avisos o los detalles: Esc los cierra
        return alertPanel_.keyPressed(key);
    if (pairing_.isVisible())
        return pairing_.keyPressed(key);
    // Abierta, la paleta se queda con el teclado.
    if (palette_.isOpen())
    {
        palette_.handleKey(key);
        return true;
    }
    if (layerHost_->isOpen())
        return layerHost_->keyPressed(key); // WS-353 (c): Esc la cierra
    if (settings_->isVisible())
        return settings_->keyPressed(key); // WS-061
    if (!view_.showRack)
        return false;

    syncKeyMap();
    const auto resolution = keyMap_.resolve(chordFromKeyPress(key), keyContext());
    if (!resolution.consumed())
    {
        // WS-249 (b): Alt+letra abre un menú (sólo si ninguna tecla de la app ni de un cue la usa).
        if (const int menu = menuForMnemonic(key); menu >= 0)
        {
            menuBar_->showMenu(menu);
            return true;
        }
        return false; // no es nuestra: la usa quien tenga el foco
    }
    if (resolution.action == KeyAction::Escape)
        return false; // no hay nada abierto que cerrar aquí: la usa quien tenga el foco
    if (!resolution.run())
    {
        // WS-249 (b), S4: Nueva y Abrir con SHOW «no hacen nada»: sin aviso (el motivo está en el menú atenuado).
        if (resolution.action == KeyAction::NewSession || resolution.action == KeyAction::OpenSession)
            return true;
        switch (resolution.blocked)
        {
        case KeyBlock::ShowMode:
            showNotice({NoticeKind::Warning, i18n::tr("app.shell.blocked.showMode")});
            break;
        case KeyBlock::Disconnected:
            showNotice({NoticeKind::Warning, i18n::tr("app.shell.blocked.link")});
            break;
        case KeyBlock::NoSnapshots:
            showNotice(
                {NoticeKind::Warning, i18n::tr("app.shell.blocked.noCues")}); // la tecla no hizo nada: se dice por qué
            break;
        case KeyBlock::None:
            break;
        }
        return true;
    }
    runKeyAction(resolution);
    return true;
}

// ---- Sesiones y barra de menús (WS-249 b) ---------------------------------------------------------------------------

void AppShell::sessionRequest(SessionRequestKind kind, const std::string& path)
{
    if (kind == SessionRequestKind::Save)
    {
        if (onSaveRequested)
            onSaveRequested();
        return;
    }
    if (onSessionRequest)
        onSessionRequest({kind, path});
}

void AppShell::showSessionProblem(const std::string& text)
{
    // Un solo aviso de fallo de sesión a la vez (el último sustituye al anterior): persistente, con «✕».
    centerUpsert({EngineNoticeKind::Session, "session.problem", true, text, {}, true});
    syncCenter();
}

void AppShell::syncSessionLabel()
{
    const auto& st = source_.state();
    const auto label = sessionLabel(shownSessionName(st.showName, st.sessionPath), st.sessionDirty);
    if (label == shownSessionLabel_)
        return;
    shownSessionLabel_ = label;
    rack_->topBar().setState(st); // el nombre (con el punto) se mide dentro de la barra superior
}

void AppShell::syncSessionNotices()
{
    const auto& st = source_.state();
    const std::string key = "session.recovered";
    if (!st.sessionRecovered)
    {
        if (center_.remove(key))
            syncCenter();
        return;
    }
    const auto clock = engineClockText
                           ? engineClockText
                           : std::function<std::string(std::int64_t)>(
                                 [](std::int64_t ms) { return juce::Time(ms).formatted("%H:%M").toStdString(); });
    const auto notice =
        describeRecovery(st, st.sessionRecoveredAtMs > 0 ? clock(st.sessionRecoveredAtMs) : std::string{});
    centerUpsert({EngineNoticeKind::Session, key, true, notice.text, notice.action, notice.actionEnabled});
}

std::vector<MenuSpec> AppShell::currentMenus()
{
    syncKeyMap();
    return buildMenus(source_.state(), linkAlive(), keyMap_, menuExtras());
}

void AppShell::setDateClock(std::function<DateClock()> clock)
{
    dateClock_ = std::move(clock);
}

MenuExtras AppShell::menuExtras() const
{
    MenuExtras extras;
    if (dateClock_)
    {
        extras.clock = dateClock_();
    }
    else
    {
        const auto now = juce::Time::getCurrentTime();
        extras.clock.nowEpochSeconds = now.toMilliseconds() / 1000;
        extras.clock.utcOffsetSeconds = now.getUTCOffsetSeconds();
    }
    extras.mac = (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
    extras.loadNotices = !loadTracker_.report().lines.empty();
    extras.extensionEntries = rack_->extensions().menuEntries(); // WS-353 (d)
    extras.helpMode = rack_->helpMode();
    extras.noticesAvailable = !settingsInfo_.noticesPath.empty();
    // WS-249 (b), ronda 3: las órdenes de sesión que el flujo ignoraría ahora salen atenuadas, no activas e inertes
    extras.dialogOpen = dialogGate_->open();
    extras.sessionBusy = extras.dialogOpen || (sessionFlowBusy && sessionFlowBusy());
    extras.sessionBusyReason =
        extras.dialogOpen ? i18n::tr("app.shell.session.busyDialog") : i18n::tr("app.shell.session.busyRunning");
    const auto& st = source_.state();
    if (!engineRestartable())
    {
        extras.restartBlocked = true;
        extras.restartBlockedShortReason = i18n::tr("app.shell.restart.reasonForeign");
    }
    else if (st.showMode)
    {
        extras.restartBlocked = true; // el propio menú pone «bloqueado en SHOW»
    }
    else if (st.sessionDirty && (st.sessionPath.empty() || st.sessionReadOnly))
    {
        extras.restartBlocked = true;
        extras.restartBlockedShortReason = i18n::tr("app.shell.restart.reasonSaveFirst");
    }
    return extras;
}

bool AppShell::menuBarVisible() const noexcept
{
    return !nativeMenu_ && options_.density != Density::Touch && view_.showRack && !view_.showPanel;
}

int AppShell::menuBarHeightFor(Density density, TextScale textScale) noexcept
{
    if (density == Density::Touch)
        return 0; // M2: en Táctil la barra se oculta
    return std::max(24, metricsFor(density, textScale).fontHeight + 10);
}

int AppShell::menuBarHeight() const noexcept
{
    return menuBarVisible() ? menuBarHeightFor(options_.density, options_.textScale) : 0;
}

int AppShell::menuForMnemonic(const juce::KeyPress& key) const
{
    const auto chord = chordFromKeyPress(key);
    if (!menuBarVisible() || !chord.valid() || !chord.alt || chord.primary || chord.shift || !isLetterKey(chord.key))
        return -1;
    const char letter = static_cast<char>('A' + (static_cast<int>(chord.key) - static_cast<int>(Key::A)));
    return menuIndexForMnemonic(letter);
}

void AppShell::useNativeMenuBar(bool on)
{
#if JUCE_MAC
    nativeMenu_ = on;
    menuModel_.setNative(on); // WS-276: cada entrada lleva su propia orden
    juce::MenuBarModel::setMacMainMenu(on ? &menuModel_ : nullptr);
    layoutAll();
#else
    (void)on; // sólo macOS tiene barra del sistema
#endif
}

void AppShell::requestRestartConfirm()
{
    if (sessionFlowBusy && sessionFlowBusy())
        return; // un diálogo, un guardado o una pregunta de sesión en curso: el panel de reinicio no se pone encima
    if (const auto reason = restartBlockedReason(); !reason.empty())
    {
        showSessionProblem(reason); // el menú ya lo atenúa; esto sólo ocurre si cambió algo entre abrirlo y elegir
        return;
    }
    showCloseView(describeRestartConfirm());
    restartConfirmPanel_ = true; // después de showCloseView, que lo apaga
    if (isShowing())
        closePanel_.grabKeyboardFocus();
}

void AppShell::runMenuCommand(MenuCommand command, const std::string& argument)
{
    const auto palette = [this](PaletteAction action) { runPaletteCommand({action, {}, {}, {}, {}}); };
    switch (command)
    {
    case MenuCommand::None:
        break;
    case MenuCommand::NewSession:
        sessionRequest(SessionRequestKind::New);
        break;
    case MenuCommand::OpenSession:
        sessionRequest(SessionRequestKind::Open);
        break;
    case MenuCommand::OpenRecent:
        sessionRequest(SessionRequestKind::OpenPath, argument);
        break;
    case MenuCommand::ClearRecent:
        notifyResult(source_.clearRecentSessions());
        break;
    case MenuCommand::SaveSession:
        sessionRequest(SessionRequestKind::Save);
        break;
    case MenuCommand::SaveSessionAs:
        sessionRequest(SessionRequestKind::SaveAs);
        break;
    case MenuCommand::RevealSession:
        if (onRevealInExplorer && !source_.state().sessionPath.empty())
            onRevealInExplorer(source_.state().sessionPath);
        break;
    case MenuCommand::OpenSettings:
        openSettings();
        break;
    case MenuCommand::Quit:
        requestClose();
        break;
    case MenuCommand::ShowRack:
        palette(PaletteAction::ShowRack);
        break;
    case MenuCommand::ShowChain:
        palette(PaletteAction::ShowChain);
        break;
    case MenuCommand::ShowCues:
        palette(PaletteAction::ShowCues);
        break;
    case MenuCommand::ShowChannels:
        palette(PaletteAction::ShowChannels);
        break;
    case MenuCommand::ShowMapping:
        palette(PaletteAction::ShowMapping);
        break;
    case MenuCommand::ShowPlugins:
        palette(PaletteAction::ShowPlugins);
        break;
    case MenuCommand::OpenPalette:
        openPalette();
        break;
    case MenuCommand::OpenLoadNotices:
        openLoadDetails();
        break;
    case MenuCommand::ShowDevice:
        palette(PaletteAction::ShowIo);
        break;
    case MenuCommand::PanicToggle:
        palette(source_.state().panic.on ? PaletteAction::PanicOff : PaletteAction::PanicOn);
        break;
    case MenuCommand::EnableShowMode:
        palette(PaletteAction::EnableShowMode);
        break;
    case MenuCommand::PairTablet:
        openPairing();
        break;
    case MenuCommand::RestartEngine:
        requestRestartConfirm();
        break;
    case MenuCommand::HelpMode:
        rack_->setHelpMode(!rack_->helpMode());
        break;
    case MenuCommand::SaveDiagnostics:
        notifyResult(source_.saveDiagnostics(std::nullopt));
        break;
    case MenuCommand::OpenNotices:
        if (onOpenNotices)
            onOpenNotices();
        break;
    case MenuCommand::ShowVersions:
        openSettings(SettingsSection::Data);
        break;
    case MenuCommand::Extension: // WS-353 (d): entrada de menú aportada por una extensión
        (void)rack_->extensions().runMenuEntry(argument, *this);
        break;
    }
}
} // namespace backlinedsp::ui
