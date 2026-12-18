#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/Tr.h"

#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/ColumnLayout.h"
#include "backlinedsp/ui/rack/ConsoleStripLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include "backlinedsp/ui/rack/SnapshotDiffLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <algorithm>
#include <map>

namespace backlinedsp::ui
{
namespace
{
juce::String utf8(const char* s)
{
    return juce::String::fromUTF8(s);
}

/// WS-308: la combinación de deshacer según la plataforma («Ctrl+Z», «Cmd+Z» en macOS) para el marcador `{shortcut}`.
std::string undoShortcutText()
{
    const bool mac = (juce::SystemStats::getOperatingSystemType() & juce::SystemStats::MacOSX) != 0;
    return keyChordLabel(KeyChord{letterKey('Z'), true, false, false}, mac);
}

/// WS-143: reparto por fila. Las tiras con la misma `y` forman una fila; todas toman la zona de lista de la que tiene
/// más contenido arriba (`splitRowHeights`), de modo que fader y medidores empiezan a la misma altura y miden lo mismo.
/// La sección de salida alinea sus medidores con los de su fila (la última).
void alignRackRows(const std::vector<std::unique_ptr<ChannelColumn>>& columns, OutputSection& output, int outputY)
{
    std::map<int, std::vector<ChannelColumn*>> rows;
    for (const auto& c : columns)
        if (c->getHeight() > 0 && c->isVisible()) // WS-225 (a): una tira fuera del banco a la vista no cuenta
            rows[c->getY()].push_back(c.get());
    for (auto& [y, row] : rows)
    {
        std::vector<int> contents;
        int budget = 0;
        int faderBase = 0;
        for (auto* c : row)
        {
            contents.push_back(c->contentHeight());
            budget = std::max(budget, c->zoneBudget());
            faderBase = std::max(faderBase, c->faderBase());
        }
        const auto split = splitRowHeights(budget, faderBase, contents);
        for (auto* c : row)
            c->setRowListZone(split.listZone);
    }
    if (!rows.empty() && output.getHeight() > 0)
    {
        auto* first = rows.rbegin()->second.front();
        // Pozo de la salida con la misma y de inicio y de fin que el de los medidores de las tiras de su fila (WS-146).
        output.setWellBand(first->getY() + first->outMeter().getY() - outputY,
                           first->getY() + first->outMeter().getBottom() - outputY);
    }
}
} // namespace

/// WS-190 (b): lo que el Rack presta a las extensiones cuando no hay shell (pruebas, capturas, demos). Lo mínimo que
/// puede hacer él solo: no hay capas ni Ajustes aportados que abrir.
class RackView::DefaultExtensionContext final : public ext::ExtensionContext
{
public:
    DefaultExtensionContext(RackView& rack, IRackSource& source) : rack_(rack), source_(source)
    {
    }
    IRackSource& source() override
    {
        return source_;
    }
    [[nodiscard]] bool showMode() const override
    {
        return source_.state().showMode;
    }
    [[nodiscard]] bool linkAlive() const override
    {
        return true;
    }
    void showNotice(const ShellNotice& notice, int durationMs) override
    {
        (void)durationMs;
        // WS-253 (a): sin ventana, la misma clase que en `AppShell::showNotice`: Info = confirmación (no se muestra);
        // un aviso o un error de la extensión sale en la línea de motivo (nunca se pierde un «no se pudo»).
        if (notice.kind == NoticeKind::Info)
            rack_.announce(juce::String::fromUTF8(notice.text.c_str()));
        else
            rack_.showReason(juce::String::fromUTF8(notice.text.c_str()),
                             notice.kind == NoticeKind::Error ? ReasonKind::Error : ReasonKind::Warning);
    }
    void copyToClipboard(const std::string& utf8, const std::string& statusText) override
    {
        juce::SystemClipboard::copyTextToClipboard(juce::String::fromUTF8(utf8.c_str()));
        rack_.announce(juce::String::fromUTF8(statusText.c_str()));
    }
    void openLayer(std::string_view layerId) override
    {
        (void)layerId; // sin shell no hay capas de la ventana
    }
    void openCutsPanel(std::string_view tabId) override
    {
        rack_.openCutsPanelOn(tabId);
    }
    void openSettings(std::string_view sectionId) override
    {
        (void)sectionId; // Ajustes es de la shell
    }
    [[nodiscard]] std::filesystem::path userDataDirectory() const override
    {
        return {};
    }

private:
    RackView& rack_;
    IRackSource& source_;
};

RackView::RackView(IRackSource& source, RackViewOptions options)
    : source_(source), density_(options.density), theme_(options.theme), animate_(options.animate), floats_(source)
{
    setLookAndFeel(&laf_);
    setTitle(tr("app.rack.title"));
    // WS-190 (b): las extensiones de la interfaz y lo que se les presta. Con shell, ella llama a `attachExtensions()`
    // al terminar de construirse; sin ella (pruebas, capturas, demos) se atan aquí.
    extensions_ = std::make_unique<ext::ExtensionRegistry>(std::move(options.extensions));
    if (options.extensionContext != nullptr)
    {
        extensionContext_ = options.extensionContext;
    }
    else
    {
        ownExtensionContext_ = std::make_unique<DefaultExtensionContext>(*this, source_);
        extensionContext_ = ownExtensionContext_.get();
    }
    cutsPanel_.setCutDetailProvider([this](const CutEntry& entry) { return extensions_->cutDetail(entry); });

    addAndMakeVisible(top_);
    addChildComponent(panicHiddenChip_); // WS-179 (b): sobre la barra, a la izquierda de SHOW, sólo mientras hace falta
    panicHiddenChip_.setIcon(Icon::Warning);
    panicHiddenChip_.setTone(ButtonTone::Danger);
    panicHiddenChip_.setToggled(true);
    help::set(panicHiddenChip_, "topbar.panic-hidden");
    panicHiddenChip_.onClick = [this]
    {
        // copias: apartar u ocultar las va quitando de las listas
        auto ids = floats_.set().panicOverIds();
        const auto& hidden = floats_.set().panicHiddenIds();
        ids.insert(ids.end(), hidden.begin(), hidden.end());
        for (const auto id : ids)
            floats_.recoverPanicHidden(id);
        syncPanicHiddenChip();
    };
    addAndMakeVisible(modeBar_); // WS-114 (b): franja de modos bajo la barra superior
    addAndMakeVisible(viewport_);
    addChildComponent(flash_); // WS-253 (a): el realce del control tocado va sobre las tiras (sin texto ni toques)
    viewport_.setViewedComponent(&content_, false);
    content_.addAndMakeVisible(output_);
    content_.addChildComponent(overview_); // WS-225 (b): la vista general ocupa el sitio de las tiras
    content_.addChildComponent(highlightFrame_);
    overview_.onTile = [this](ChannelId id) { jumpToChannel(id); };
    overview_.onClearPeaks = [this] { clearPeaks(); };
    addChildComponent(bankBar_); // WS-225 (a): sólo cuando los canales no caben en una fila
    bankBar_.onSelect = [this](const std::string& id) { selectBank(id); };
    content_.painter = [this](juce::Graphics& g)
    {
        // WS-225 (a): una posición libre de un banco de grupo, como en la maqueta: recuadro de trazos con «libre».
        if (holes_.empty())
            return;
        const auto font = theme_.uiFont(density_);
        for (const auto& r : holes_)
        {
            juce::Path outline;
            outline.addRoundedRectangle(r.toFloat().reduced(1.0f), theme_.cornerRadius());
            juce::Path dashed;
            const float dashes[] = {6.0f, 4.0f};
            juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, dashes, 2);
            g.setColour(theme_.outline());
            g.fillPath(dashed);
            g.setColour(theme_.textSecondary());
            g.setFont(font);
            g.drawText(tr("app.rack.slot.free"), r, juce::Justification::centred, false);
        }
    };
    output_.onOpenIo = [this] { showIo(true); };
    uiPrefs_ = std::make_unique<UiPrefs>(); // sólo en memoria hasta que la app dé una carpeta
    floats_.setUiPrefs(uiPrefs_.get());
    // WS-123: las ventanas de editor son owned de la ventana de nivel superior de la app (sólo Windows y conexión
    // local)
    ownership_ = std::make_unique<EditorOwnership>(source_);
    ownership_->setAppWindowProvider(
        [this]() -> void*
        {
            auto* peer = getPeer();
            return peer != nullptr ? peer->getNativeHandle() : nullptr;
        });
    floats_.setOwnership(ownership_.get());
    floats_.onChanged = [this] { onFloatingChanged(); };
    floats_.onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
    // WS-179 (b), F4: ninguna flotante puede quedar sobre PÁNICO, SHOW ni los botones de cue de la barra
    floats_.protectedZonesProvider = [this] { return protectedFloatZones(); };
    // WS-075: el vertical sólo aparece con muchos canales (Pro) que no caben en dos filas. WS-146: el horizontal sólo
    // en Táctil, cuando una fila no cabe (la barra no aparece si el contenido cabe).
    viewport_.setScrollBarsShown(true, true);
    // El arrastre con un dedo lo usan los slots y los faders; el scroll es con barras, rueda o dos dedos (mouseDrag).
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
    addMouseListener(this, true);

    // WS-154: «?» entra en el modo ayuda (para salir, la capa recoge el segundo toque en «?»; también Esc)
    help_.setHelpButton(&modeBar_.helpButton());
    help_.setPassThrough(&top_.panicButton()); // PÁNICO funciona siempre, también en modo ayuda
    help_.setEditorGapProvider([this] { return dockedEditorGap(); });
    modeBar_.helpButton().onClick = [this] { help_.setMode(!help_.mode()); };

    // WS-153 (fase c): el contador de la barra abre el panel de cortes. PÁNICO, el propio contador y «?» siguen
    // recibiendo los toques con el panel abierto.
    addChildComponent(cutsPanel_);
    cutsPanel_.addPassThrough(&top_.panicButton());
    cutsPanel_.addPassThrough(&top_.cutsCounter());
    cutsPanel_.addPassThrough(&modeBar_.helpButton());
    // En directo nada de la barra puede costar dos toques: SHOW y los cues anterior y siguiente (y el bloque del cue)
    // responden al primer toque con el panel abierto, igual que PÁNICO.
    cutsPanel_.addPassThrough(&top_.showSwitch());
    cutsPanel_.addPassThrough(&top_.prevButton());
    cutsPanel_.addPassThrough(&top_.nextButton());
    cutsPanel_.addPassThrough(&top_.snapshotBlock());
    top_.onCuts = [this] { toggleCutsPanel(); };
    // WS-252 (c): tocar «ESCUCHA · …» / «SOLO EN LA PA · …» quita todos los solos (una orden `channel.solo` por canal).
    cutsPanel_.addPassThrough(&top_.soloIndicator());
    top_.onSoloClear = [this](const std::vector<ChannelId>& channels)
    {
        CommandResult result = CommandResult::NoChange;
        for (const auto& id : channels)
        {
            const auto one = source_.setSolo(id, false);
            if (one == CommandResult::Ok || result == CommandResult::NoChange)
                result = one;
        }
        report(result, tr("app.rack.toast.soloCleared"));
    };
    cutsPanel_.onClosed = [this]
    {
        top_.cutsCounter().setOpen(false);
        if (onPanelClosed)
            onPanelClosed();
    };
    cutsPanel_.onShown = [this](const std::string& id)
    {
        if (onPanelShown)
            onPanelShown(id);
    };
    cutsPanel_.onAlertAction = [this](const std::string& key)
    {
        if (onAlertAction)
            onAlertAction(key);
    };
    cutsPanel_.escapeBlocked = [this] { return help_.mode(); }; // con el modo ayuda, el primer Esc es del modo ayuda
    cutsPanel_.onReset = [this]
    {
        // No cambia el audio: vale con SHOW. El historial se conserva (el motor añade una marca de reinicio).
        const auto hhmm = juce::Time::getCurrentTime().formatted("%H:%M").toStdString();
        report(source_.resetXruns(), juce::String::fromUTF8(cuts::resetDoneText(hhmm).c_str()));
    };
    cutsPanel_.onExport = [this] { report(source_.saveDiagnostics(std::nullopt), tr("app.rack.toast.diagnostics")); };
    cutsPanel_.onCopy = [this](const std::string& text)
    {
        juce::SystemClipboard::copyTextToClipboard(juce::String::fromUTF8(text.c_str()));
        showStatus(tr("app.rack.toast.cutsCopied"));
    };
    cutsPanel_.onGoToDevice = [this]
    {
        cutsPanel_.close();
        showIo(true); // Canales › Dispositivo; con SHOW la vista abre igual (el cambio de búfer sigue bloqueado)
    };
    cutsPanel_.onRequestLog = [this](std::uint64_t sinceSeq) { (void)source_.requestXrunLog(sinceSeq); };
    top_.onSnapshotStep = [this](int delta)
    {
        previewSnapshot(delta, false);
        report(source_.stepSnapshot(delta));
    };
    top_.onSnapshotPreview = [this](int delta, bool on) { previewSnapshot(delta, on); };
    top_.onSnapshotBlock = [this] { showSnapshots(true); }; // WS-091: el bloque de snapshot abre Snapshots
    top_.onShowMode = [this](bool on)
    { report(source_.setShowMode(on), on ? tr("app.rack.show.on") : tr("app.rack.show.off")); };
    top_.onShowDisableArmed = [this] { showReason(tr("app.rack.show.disarm"), ReasonKind::Hint); };
    // WS-050 (b): un toque enciende el pánico; apagarlo exige mantener pulsado (la barra lo avisa si el toque fue
    // corto).
    top_.onPanic = [this](bool on)
    {
        if (on)
            help_.setMode(false); // activar el pánico saca del modo ayuda
        report(source_.setPanic(on), on ? tr("app.rack.panic.on") : tr("app.rack.panic.off"));
    };
    top_.onPanicHoldHint = [this] { showReason(juce::String::fromUTF8(panicHoldHint().c_str()), ReasonKind::Hint); };
    modeBar_.onMode = [this](Mode mode) { showMode(mode); };
    modeBar_.onModeBlocked = [this](const juce::String& reason) { showReason(reason); };
    modeBar_.onSettings = [this]
    {
        cutsPanel_.close();                            // WS-153 (c): Ajustes es otra capa
        if (settingsOpen_ && onSettingsCloseRequested) // WS-114 (b): el icono con Ajustes abierta la cierra
            onSettingsCloseRequested();
        else if (onSettingsRequested) // WS-037 (b)
            onSettingsRequested();
        else
            showReason(tr("app.rack.settings.demo"), ReasonKind::Warning);
    };
    modeBar_.onLibrary = [this]
    {
        // CA-b6: la biblioteca es un cajón, no un modo: sobre el Rack o sobre la Cadena; desde otro modo se pasa al
        // Rack.
        if (pluginsVisible())
        {
            closeLayer();
            return;
        }
        if (onBeforeModeChange)
            onBeforeModeChange();
        if (nav_.mode != Mode::Rack && nav_.mode != Mode::Chain)
            showView(MainView::Rack);
        else if (nav_.layer == Layer::Plugin)
            closeLayer();
        showPlugins(true);
    };
    modeBar_.onPalette = [this]
    {
        cutsPanel_.close(); // WS-153 (c): la paleta es otra capa
        if (onPaletteRequested)
            onPaletteRequested();
    };

    source_.setListener([this](const RackChange& c) { onSourceChanged(c); });
    // QA de WS-166 (a): un rechazo tardío de patch u `outBus` se avisa siempre en la vista que está a la vista, esté o
    // no creada la de Canales (que sólo se redibuja con lo publicado).
    installPatchRejectedListener();

    startMs_ = juce::Time::getMillisecondCounter();
    rebuildColumns();
    top_.setState(source_.state());
    top_.setPanic(source_.state().panic, steadyNowMs()); // WS-050 (b)
    modeBar_.setState(source_.state());
    modeBar_.setActiveMode(nav_.mode);
    applyStyle();
    if (ownExtensionContext_ != nullptr)
        attachExtensions();
    startTimerHz(animationHz);
}

RackView::~RackView()
{
    stopTimer();
    extensions_->detach(); // antes de destruir el panel y sus vistas aportadas
    source_.setListener({});
    if (library_ != nullptr)
        library_->setLibraryListener({});
    viewport_.setViewedComponent(nullptr, false);
    setLookAndFeel(nullptr);
}

void RackView::setDensity(Density density)
{
    density_ = density;
    applyStyle();
}

void RackView::setThemeMode(ThemeMode mode)
{
    theme_ = Theme(mode);
    applyStyle();
}

void RackView::applyStyle()
{
    laf_.setStyle(theme_, density_);
    top_.setStyle(theme_, density_);
    panicHiddenChip_.setStyle(theme_.mode(), density_, currentTextScale()); // WS-179 (b)
    modeBar_.setStyle(theme_, density_);
    help_.setStyle(theme_.mode(), density_, currentTextScale());      // WS-154
    cutsPanel_.setStyle(theme_.mode(), density_, currentTextScale()); // WS-153 (c)
    if (snapshots_)
        snapshots_->setStyle(theme_, density_);
    if (mapping_)
        mapping_->setStyle(theme_, density_); // WS-114 (d)
    if (channels_)
        channels_->setStyle(theme_, density_); // WS-114 (c): incluye Dispositivo (la antigua pantalla I/O)
    if (chain_)
        chain_->setStyle(theme_, density_);
    if (choice_)
        choice_->setStyle(theme_, density_);
    if (keyPanel_)
        keyPanel_->setStyle(theme_, density_);
    if (routePanel_)
        routePanel_->setStyle(theme_, density_);
    if (plugins_)
        plugins_->setStyle(theme_, density_);
    if (screen_)
        screen_->setStyle(theme_, density_);
    for (auto& c : columns_)
        c->setStyle(theme_.mode(), density_, currentTextScale());
    output_.setStyle(theme_.mode(), density_, currentTextScale());
    bankBar_.setStyle(theme_, density_);  // WS-225 (a)
    overview_.setStyle(theme_, density_); // WS-225 (b)
    highlightFrame_.colour = theme_.stateFill(ControlState::Selected);
    resized();
    repaint();
}

int RackView::idealHeight(int slotCount) const
{
    const auto m = layoutFor(density_, currentTextScale());
    const int cards = std::max(slotCount, 1);
    const int zone = cards * m.cardFull + (cards - 1) * m.cardGap + stripFooterHeight(m, 1); // WS-205: + la ruta
    // S = sc + F + Z con F = clamp(r(0,25 x S)): punto fijo (sube a saltos de 1 px y se estabiliza enseguida).
    int strip = stripChrome(m) + zone;
    for (int i = 0; i < 16; ++i)
    {
        const int next = stripChrome(m) + faderHeight(m, strip + windowChrome(m)) + zone;
        if (next == strip)
            break;
        strip = next;
    }
    return RackTopBar::preferredHeight(density_) + RackModeBar::preferredHeight(density_) + 2 * m.gap + strip;
}

void RackView::setUiPrefsDirectory(std::filesystem::path directory)
{
    uiPrefs_ = std::make_unique<UiPrefs>(std::move(directory));
    uiPrefs_->load();
    floats_.setUiPrefs(uiPrefs_.get());
    pushPrefsToColumns();
    bankWanted_ = uiPrefs_->rackBank.value_or(std::string{}); // WS-225 (a): sin valor o desconocido = el primero
    layoutContent();
    if (chain_) // WS-210: lo guardado de la Cadena (botón «Miniaturas»)
        chain_->setChainThumbnails(uiPrefs_->chainThumbnails.value_or(false));
    if (screen_) // WS-209 (c)
    {
        screen_->setSideCollapsed(uiPrefs_->pluginSideCollapsed.value_or(false));
        screen_->setChannelCollapsed(uiPrefs_->pluginChannelCollapsed.value_or(false));
        screen_->setFaderSizes(uiPrefs_->pluginFaderSizeNormal.value_or(0),
                               uiPrefs_->pluginFaderSizeTouch.value_or(0)); // WS-219 (a)
    }
}

void RackView::saveFaderSize(bool touch, int size)
{
    // WS-219 (a): sólo un gesto del usuario escribe el tamaño (nunca el plegado automático); se relee antes de
    // escribir.
    if (uiPrefs_ == nullptr)
        return;
    if (uiPrefs_->persistent())
        uiPrefs_->load();
    (touch ? uiPrefs_->pluginFaderSizeTouch : uiPrefs_->pluginFaderSizeNormal) = size;
    uiPrefs_->save();
}

void RackView::saveChainThumbnails(bool on)
{
    // WS-210: otra parte de la app pudo guardar el aspecto desde la última vez: se relee antes de escribir.
    if (uiPrefs_ == nullptr)
        return;
    if (uiPrefs_->persistent())
        uiPrefs_->load();
    uiPrefs_->chainThumbnails = on;
    uiPrefs_->save();
}

void RackView::saveSideCollapsed(bool collapsed)
{
    // WS-209 (c): sólo un toque del usuario escribe la preferencia (nunca el plegado automático). Se relee antes de
    // escribir por si otra parte de la app guardó el aspecto.
    if (uiPrefs_ == nullptr)
        return;
    if (uiPrefs_->persistent())
        uiPrefs_->load();
    uiPrefs_->pluginSideCollapsed = collapsed;
    uiPrefs_->save();
}

void RackView::saveChannelCollapsed(bool collapsed)
{
    // WS-209 (c): igual que `saveSideCollapsed`, para la columna del canal.
    if (uiPrefs_ == nullptr)
        return;
    if (uiPrefs_->persistent())
        uiPrefs_->load();
    uiPrefs_->pluginChannelCollapsed = collapsed;
    uiPrefs_->save();
}

void RackView::setShowThumbnails(bool show)
{
    showThumbnails_ = show;
    for (auto& c : columns_)
        c->setShowThumbnails(show);
    if (chain_)
        chain_->setShowThumbnails(show);
    if (plugins_)
        plugins_->setShowThumbnails(show); // WS-078: también las tarjetas de la biblioteca
    if (screen_)
        screen_->setShowThumbnails(show); // WS-209 (c): las miniaturas de la columna de la cadena
}

void RackView::pushPrefsToColumns()
{
    for (auto& c : columns_)
    {
        c->setPrefs(prefs_.get(), uiPrefs_.get());
        c->setShowThumbnails(showThumbnails_);
    }
}

void RackView::rebuildColumns()
{
    columns_.clear();
    const auto& st = source_.state();
    for (std::size_t i = 0; i < st.channels.size(); ++i)
    {
        auto c = std::make_unique<ChannelColumn>(source_);
        c->setStyle(theme_.mode(), density_, currentTextScale());
        c->setPrefs(prefs_.get(), uiPrefs_.get());
        c->setShowThumbnails(showThumbnails_);
        c->setFloating(&floats_.set()); // WS-113: indicador «ventana abierta» en las tarjetas
        c->onOpenScreen = [this](PluginId id) { showPluginScreen(true, id); };
        c->onEye = [this](PluginId id)
        {
            touchPlugin(id); // WS-209 (a)
            toggleFloatingEditor(id);
        }; // WS-155
        c->onTouched = [this](PluginId id) { touchPlugin(id); };
        c->onOpenPanel = [this](ChannelId ch) { openChannelPanel(ch); };
        c->onOpenChainAt = [this](ChannelId ch, PluginId first)
        {
            showChain(true, ch);
            if (chain_ && first.isValid())
                chain_->selectNode(makeNodeId(NodeSpace::Plugin, first.value));
        };
        c->onResult = [this](CommandResult r) { report(r); };
        wireDropCallbacks(*c);
        c->onChoice = [this](PluginId id, SlotChoice choice)
        {
            if (choice.action == SlotAction::Open)
            {
                showPluginScreen(true, id);
                return;
            }
            if (choice.action == SlotAction::KeyFrom) // WS-204
            {
                openKeyMenu(id);
                return;
            }
            // WS-076: mover y copiar desde el menú también se pueden deshacer.
            RackUndo pending;
            const bool undoable = choice.action == SlotAction::MoveUp || choice.action == SlotAction::MoveDown ||
                                  choice.action == SlotAction::MoveToChannel ||
                                  choice.action == SlotAction::CopyToChannel;
            if (undoable)
            {
                const bool copy = choice.action == SlotAction::CopyToChannel;
                pending.kind = copy ? UndoKind::Copy : UndoKind::Move;
                pending.plugin = id;
                pending.before = allPluginIds(source_.state());
                for (const auto& ch : source_.state().channels)
                    for (std::size_t i = 0; i < ch.slots.size(); ++i)
                        if (ch.slots[i].id == id)
                        {
                            pending.channel = copy ? choice.target : ch.id;
                            pending.index = static_cast<int>(i);
                            pending.label = ch.slots[i].label;
                        }
            }
            const auto r = applySlotChoice(source_, id, choice);
            if (undoable && r == CommandResult::Ok)
                undo_ = pending;
            if (choice.action == SlotAction::Replace && r == CommandResult::NoChange)
                requestReplacePlugin(id); // la lógica del menú no envía nada: sustituir pasa por la biblioteca
            else
                report(r);
        };
        c->onOpenChain = [this](ChannelId ch) { showChain(true, ch); };
        c->onMenu = [this](ChannelId ch) { openChannelMenu(ch); };
        c->onRouteRequested = [this](ChannelId ch) { openRouteMenu(ch); }; // WS-205
        c->onAddRequested = [this](ChannelId ch) { requestAddPlugin(ch); };
        c->onMute = [this](ChannelId ch, bool on) { report(source_.setMute(ch, on)); };
        c->onSolo = [this](ChannelId ch, bool on) { report(source_.setSolo(ch, on)); };
        c->onChainBypass = [this](ChannelId ch, bool on) { report(source_.setChainBypass(ch, on)); };
        c->onTrim = [this](ChannelId ch, float db) { report(source_.setTrimDb(ch, db)); };
        c->onStatus = [this](const std::string& s, NoticeClass cls)
        { routeNotice(juce::String::fromUTF8(s.c_str()), cls); };
        c->onContentChanged = [this] { alignRackRows(columns_, output_, grid_.output.y); };
        content_.addAndMakeVisible(*c);
        columns_.push_back(std::move(c));
        updateColumn(i);
    }
    output_.setOutputs(usedOutputs(st));
    output_.setLocked(st.showMode);
    layoutContent();
}

void RackView::updateColumn(std::size_t index)
{
    const auto& st = source_.state();
    const auto& ch = st.channels[index];
    std::vector<std::pair<ChannelId, juce::String>> targets;
    for (std::size_t j = 0; j < st.channels.size(); ++j)
        if (j != index)
            targets.emplace_back(st.channels[j].id, juce::String(static_cast<int>(j) + 1) + "  " +
                                                        juce::String::fromUTF8(st.channels[j].name.c_str()));
    columns_[index]->setDevicePorts(devicePortCount(st, true), devicePortCount(st, false)); // WS-196
    columns_[index]->setView(ch, static_cast<int>(index), st.showMode, std::move(targets));
}

void RackView::previewSnapshot(int delta, bool on)
{
    const int next = on && (delta == -1 || delta == 1) ? delta : 0;
    if (next == previewDelta_)
        return;
    previewDelta_ = next;
    applyPreview();
}

void RackView::applyPreview()
{
    const auto& st = source_.state();
    PreviewMarks marks;
    if (previewDelta_ != 0)
    {
        const int target = neighbourSnapshotIndex(st, previewDelta_);
        if (target >= 0)
            marks = previewMarks(diffAgainstSnapshot(st, target));
    }
    const auto has = [](const auto& list, const auto& id)
    { return std::find(list.begin(), list.end(), id) != list.end(); };
    for (auto& column : columns_)
    {
        ColumnPreview cp;
        const auto id = column->channelId();
        cp.header = has(marks.header, id);
        cp.trim = has(marks.trim, id);
        cp.mute = has(marks.mute, id);
        cp.sends = has(marks.sends, id);
        for (const auto& slot : column->view().slots)
            if (has(marks.slots, slot.id))
                cp.slots.push_back(slot.id);
        column->setPreview(cp);
    }
}

int RackView::closeAllFloatingWindows()
{
    const int n = floats_.closeAll();
    if (n == 0)
        showReason(tr("app.rack.floats.none"), ReasonKind::Hint); // no pasó nada: se dice por qué
    else
        confirm(tr("app.rack.floats.closed", {{"count", n}}));
    return n;
}

FloatingEditors::ToggleResult RackView::toggleFloatingEditor(PluginId plugin)
{
    // WS-155: el ojo. Misma ruta que «Flotante» (FloatingEditors::open) pero sin tocar modo, selección ni pantalla.
    // `fromTouch` = true como el botón «Flotante»: el toque es del usuario, FloatingEditors aplica las guardas.
    return floats_.toggle(plugin, true);
}

std::vector<juce::Rectangle<int>> RackView::protectedFloatZones()
{
    // WS-179 (b), F4: lo que el usuario necesita en directo y una ventana de plugin no puede tapar. Coordenadas de
    // pantalla; con la barra oculta (sin Rack a la vista) no hay nada que proteger.
    std::vector<juce::Rectangle<int>> zones;
    if (!isVisible() || !top_.isVisible())
        return zones;
    constexpr int kSlop = 6; // holgura: el dedo no es un píxel
    const auto add = [&zones](juce::Component& c)
    {
        if (c.isVisible() && c.getWidth() > 0 && c.getHeight() > 0)
            zones.push_back(c.getScreenBounds().expanded(kSlop));
    };
    add(top_.panicButton());
    add(top_.showSwitch());
    add(top_.prevButton());
    add(top_.nextButton());
    add(top_.snapshotBlock());
    return zones;
}

void RackView::onFloatingChanged()
{
    for (auto& c : columns_)
        c->setFloating(&floats_.set());
    for (std::size_t i = 0; i < columns_.size(); ++i)
        columns_[i]->cards().refresh();
    if (chain_)
        chain_->setFloating(&floats_.set()); // WS-155
    if (screen_)
        screen_->floatingChanged();
    syncPanicHiddenChip(); // WS-179 (b)
}

void RackView::childrenChanged()
{
    raisePanicChip();
}

void RackView::visibilityChanged()
{
    // WS-234: si el Rack entero se oculta (otra pestaña de la app) con la pantalla de plugin a medio uso, su editor
    // incrustado no puede quedarse flotando encima de lo que se vea; al volver se reabre como al entrar.
    if (!screen_ || !screen_->isVisible())
        return;
    if (isVisible())
        screen_->resumeAfterShow();
    else
        screen_->suspendEditor();
}

void RackView::raisePanicChip()
{
    if (raisingChip_ || !panicHiddenChip_.isVisible())
        return;
    const int index = getIndexOfChildComponent(&panicHiddenChip_);
    if (index < 0)
        return;
    const int last = getNumChildComponents() - 1;
    // Sólo la capa de ayuda puede quedar por encima del aviso, y sólo cuando está a la vista y arriba del todo (cuando
    // se muestra se pone al frente por sí sola; el resto del tiempo es la hija de más abajo)
    const bool helpOnTop = help_.isVisible() && getIndexOfChildComponent(&help_) == last;
    if (index == (helpOnTop ? last - 1 : last))
        return;
    raisingChip_ = true;
    if (helpOnTop)
        panicHiddenChip_.toBehind(&help_);
    else
        panicHiddenChip_.toFront(false);
    raisingChip_ = false;
}

void RackView::syncPanicHiddenChip()
{
    const auto texts = floats_.panicHiddenTexts();
    const auto& text = texts.full;
    const bool show = text.isNotEmpty() && top_.isVisible();
    panicHiddenChip_.setVisible(show);
    if (!show)
        return;
    panicHiddenChip_.setAccessibleName(tr("app.rack.panicChip.a11y", {{"text", text.toStdString()}}));
    panicHiddenChip_.setText(text);
    // Dónde: 1) en la zona del título, sobre la marca «BacklineDSP» y SIN tapar el nombre del show ni la insignia SHOW;
    // si ahí no cabe un aviso legible (barra estrecha: la zona puede medir 0 px), 2) en una franja propia bajo la barra
    // y la franja de modos. En ningún caso encima de PÁNICO, SHOW, los cues, el estado (kHz · búfer · CPU) ni el
    // contador de cortes.
    const auto bar = top_.getBounds();
    const auto title = top_.titleArea();
    const auto geometry = top_.titleGeometry();
    int right = title.getRight();
    if (!geometry.name.isEmpty())
        right = std::min(right, geometry.name.getX() - 8);
    else if (!geometry.badge.isEmpty())
        right = std::min(right, geometry.badge.getX() - 8);
    const int availTitle = std::max(0, right - title.getX());
    const int height =
        std::min(bar.getHeight(), std::max(panicHiddenChip_.iconSide(), RackTopBar::preferredHeight(density_) - 8));
    const int minLegible =
        3 * panicHiddenChip_.iconSide(); // icono y unas palabras: el texto completo va en el nombre accesible
    const auto& short1 = texts.brief;    // forma breve con su clave (WS-305)
    // En el título sólo si el aviso se lee entero (con o sin el «Ventana de »); si no, en la franja propia
    const int fullIdeal = panicHiddenChip_.idealWidth();
    panicHiddenChip_.setText(short1);
    const int shortIdeal = panicHiddenChip_.idealWidth();
    if (!title.isEmpty() && std::max(shortIdeal, minLegible) <= availTitle)
    {
        panicHiddenChip_.setText(fullIdeal <= availTitle ? text : short1);
        const int width = std::min(availTitle, std::max(panicHiddenChip_.idealWidth(), minLegible));
        panicHiddenChip_.setBounds(bar.getX() + title.getX(), bar.getY() + (bar.getHeight() - height) / 2, width,
                                   height);
        return;
    }
    panicHiddenChip_.setText(text);
    // Franja propia: bajo la barra superior y la franja de modos (nunca sobre los controles de directo)
    const int margin = 8;
    const int stripW = std::max(0, getWidth() - 2 * margin);
    const int width = std::min(stripW, std::max(panicHiddenChip_.idealWidth(), minLegible));
    panicHiddenChip_.setBounds(margin, modeBar_.getBottom() + 4, width, height);
    raisePanicChip(); // la franja cae sobre el contenido del Rack: por encima de él para que se vea y reciba el toque
}

PanelOrigin RackView::panelOriginFor(Mode mode) noexcept
{
    switch (mode)
    {
    case Mode::Chain:
        return PanelOrigin::Chain;
    default:
        return PanelOrigin::Rack;
    }
}

void RackView::returnToOrigin(Mode origin)
{
    switch (origin)
    {
    case Mode::Chain:
        showChain(true);
        break;
    default:
        break; // el Rack (o el modo que quedó a la vista) ya se ve
    }
}

void RackView::requestAddAfter(PluginId after)
{
    const auto& st = source_.state();
    for (const auto& c : st.channels)
        for (std::size_t i = 0; i < c.slots.size(); ++i)
            if (c.slots[i].id == after)
            {
                if (st.showMode)
                {
                    report(CommandResult::Locked);
                    return;
                }
                if (library_ == nullptr)
                {
                    showReason(tr("app.rack.library.offline"));
                    return;
                }
                panelReturn_.active = true;
                panelReturn_.plugin = after;
                panelReturn_.origin = nav_.mode; // el cajón es otra capa sobre el mismo modo de origen
                // El cajón sale del panel (editor.hide) y, al elegir, entra en el del plugin nuevo.
                showPlugins(true, PluginLibraryView::PickTarget{c.id, static_cast<int>(i) + 1});
                if (!pluginsVisible())
                    panelReturn_ = {};
                return;
            }
    report(CommandResult::NotFound);
}

// WS-226: el mismo camino que «+» del panel (`requestAddAfter`), pero desde un canal sin plugins.
void RackView::requestAddInEmptyChannel(ChannelId channel)
{
    // La zona «Añadir plugin» de la tira del canal ya sabe explicar SHOW y el límite de la edición sin abrir nada, y
    // abre la biblioteca con destino el canal: se pasa por ella (el mismo camino que añadir en el Rack).
    panelReturn_.active = true;
    panelReturn_.plugin = PluginId{};
    panelReturn_.channel = channel;
    panelReturn_.origin = nav_.mode;
    for (auto& c : columns_)
        if (c->channelId() == channel)
        {
            c->requestAddPlugin();
            break;
        }
    if (!pluginsVisible())
        panelReturn_ = {};
}

std::vector<std::uint32_t> RackView::slotIdsOf(ChannelId channel) const
{
    std::vector<std::uint32_t> ids;
    for (const auto& ch : source_.state().channels)
        if (ch.id == channel)
            for (const auto& slot : ch.slots)
                ids.push_back(slot.id.value);
    return ids;
}

void RackView::checkOpenOnAdd()
{
    if (!pendingAdd_.active)
        return;
    if (juce::Time::getMillisecondCounter() > pendingAdd_.untilMs)
    {
        pendingAdd_ = {};
        return;
    }
    // WS-113: con «Añadir y seguir» pueden haberse añadido varios: se entra en el último (el de más atrás)
    std::uint32_t added = 0;
    for (const auto id : slotIdsOf(pendingAdd_.channel))
        if (std::find(pendingAdd_.before.begin(), pendingAdd_.before.end(), id) == pendingAdd_.before.end())
            added = id;
    if (added != 0)
    {
        pendingAdd_ = {};
        const auto panel = panelReturn_;
        panelReturn_ = {};
        if (panel.active)
            nav_.mode = panel.origin; // WS-113: el «+» del panel conserva el modo de origen (ModeNav)
        showPluginScreen(true, PluginId{added});
    }
}

void RackView::onSourceChanged(const RackChange& change)
{
    // WS-269: las extensiones se enteran de todo cambio, con el panel cerrado también y antes de que el Rack lo
    // reparta; si cambió la disponibilidad de alguna, las pestañas se rehacen y se avisa a la shell.
    if (extensions_->attached() && extensions_->handleChange(change))
    {
        cutsPanel_.setExtensionTabs(ext::cutsTabSpecs(*extensions_, *extensionContext_));
        if (onExtensionsChanged)
            onExtensionsChanged();
    }
    if (onSourceChange)
        onSourceChange(change); // WS-353 (c): la capa aportada abierta sigue el mismo flujo
    if (screen_)
        screen_->guardHiddenEditor(); // WS-234: ningún editor incrustado visible con la pantalla de plugin oculta
    checkOpenOnAdd();                 // WS-092
    if (floats_.count() > 0 && (!change.plugins.empty() || !change.channels.empty()))
        floats_.refresh(); // WS-113: una ventana flotante cerrada por el usuario o un plugin quitado
    if (change.chainTransfer)
        onChainTransfer(); // WS-083
    if (flow_.step != FlowStep::Idle)
        pumpFlow(); // WS-083
    const auto& st = source_.state();
    lastTouched_.syncSession(st.sessionId); // otra sesión: se olvida todo (los ids numéricos se repiten entre sesiones)
    // WS-225 (b): lo mismo con los picos retenidos (otra sesión o `session.new`: los ids de canal se repiten), y se
    // podan los de canales que ya no existen para que uno nuevo con ese id no herede el pico.
    syncPeakSession();
    if (!change.channels.empty() || change.top)
    {
        peaks_.prune(st.channels);
        bankBar_.setOverviewAlert(peaks_.count(st.channels));
    }
    if (!change.channels.empty() || !change.plugins.empty() || change.top)
        lastTouched_.prune(st); // WS-209 (a): olvida canales y plugins que ya no existen o cambiaron de canal
    bool idsMatch = columns_.size() == st.channels.size();
    for (std::size_t i = 0; idsMatch && i < columns_.size(); ++i)
        idsMatch = columns_[i]->channelId() == st.channels[i].id;
    if (!idsMatch)
    {
        rebuildColumns();
    }
    else
    {
        // Con el modo SHOW cambia el bloqueo de todas las cadenas aunque ningún canal haya cambiado de datos.
        const bool all = change.top;
        for (std::size_t i = 0; i < columns_.size(); ++i)
            if (all ||
                std::find(change.channels.begin(), change.channels.end(), st.channels[i].id) != change.channels.end())
                updateColumn(i);
        layoutContent();
    }
    // WS-075: las zonas de tarjetas leen de la fuente y deciden solas si les toca (la fuente sólo admite un oyente).
    for (auto& c : columns_)
        c->handleChange(change);
    if (change.io) // WS-196: otro dispositivo (más o menos canales físicos): las cabeceras rotulan lo que falta
        for (auto& c : columns_)
            c->setDevicePorts(devicePortCount(st, true), devicePortCount(st, false));
    if (change.top || change.io || !change.channels.empty()) // WS-196: `io`, otro dispositivo con otras salidas
    {
        output_.setOutputs(usedOutputs(st));
        output_.setLocked(st.showMode);
    }
    // WS-081: el chip de la barra y las marcas de la vista previa dependen de los valores vivos, no solo del snapshot.
    if (change.top || change.io || change.listen || !change.channels.empty() || !change.plugins.empty())
        top_.setState(st); // WS-091: `io` trae los xruns del estado; WS-252 (c): `listen` trae el indicador de solo
    if (previewDelta_ != 0)
        applyPreview();
    if (change.top)
    {
        top_.setPanic(st.panic, steadyNowMs()); // WS-050 (b)
    }
    if (change.top || change.usage)
        modeBar_.setState(st);
    if (cutsPanel_.isOpen()) // WS-153 (c): el panel sigue al estado y al historial mientras está abierto
    {
        if (change.io || change.top)
            syncCutsPanel();
        if (change.xrunLog)
            cutsPanel_.setLog(source_.cutsLog());
        cutsPanel_.handleChange(change); // WS-190 (b): las vistas aportadas siguen el mismo flujo
    }
    if (mapping_ && mapping_->isVisible() &&
        (change.control || change.top || change.snapshots || !change.channels.empty() || !change.plugins.empty()))
        mapping_->refresh(); // WS-114 (d): bindings, último mensaje MIDI, snapshots, canales, plugins y SHOW
    if (snapshots_ && snapshots_->isVisible() &&
        (change.snapshots || change.top || !change.channels.empty() || !change.plugins.empty()))
        snapshots_->refresh(); // WS-081: "qué cambiará" depende también de los valores vivos
    if (channels_ && channels_->isVisible())
        channels_->refresh(); // WS-114 (c): lista, ficha, dispositivo, patch, xruns, loopback y bloqueo del modo SHOW
    if (chain_ && chain_->isVisible() &&
        (change.top || change.usage || !change.chains.empty() ||
         (chain_->chainThumbnails() && !change.thumbnails.empty()))) // usage: WS-048 (b); WS-210: una captura nueva
        chain_->refresh();
    if (plugins_ && plugins_->isVisible() && (change.top || change.usage || !change.channels.empty()))
        plugins_->refresh(); // modo SHOW, limite de plugins y canales de destino
    if (screen_ && screen_->isVisible() &&
        (change.top || !change.plugins.empty() || !change.channels.empty() || !change.chains.empty() ||
         !change.thumbnails.empty()))
        screen_->refresh(); // parámetros, editor, bypass, vecinos y modo SHOW del plugin mostrado
}

void RackView::layoutContent()
{
    const auto lm = layoutFor(density_, currentTextScale());
    const bool touch = density_ == Density::Touch;
    const auto area = rackArea();
    const int outW = outWidth(lm, std::min(std::max(static_cast<int>(output_.outputs().size()), 1), 8));
    const int strips = static_cast<int>(columns_.size());
    const int outputs = static_cast<int>(output_.outputs().size());
    // WS-225 (a2): seis tiras por banco; en Táctil, cinco si con seis el área del nombre queda por debajo de 80 px.
    {
        const auto numberFont =
            FontRegistry::instance().consoleFont(ConsoleRole::ChannelNumber, density_, currentTextScale());
        const int twoDigits = juce::GlyphArrangement::getStringWidthInt(numberFont, "00");
        const int titleLeft = headerTitleLeft(lm, touch, headerNumberWidth(lm, touch, twoDigits, twoDigits));
        bankSize_ = bankSizeFor(lm, touch, area.getWidth() - bankBlockWidth(lm), outputs, titleLeft);
    }
    banks_ = computeBanks(source_.state().channels, bankSize_); // WS-225 (a)
    const auto* chosen = findBank(banks_, resolveBankId(banks_, bankWanted_));
    const bool todos = chosen == nullptr || chosen->kind == BankKind::All;
    int viewW = 0;
    int viewH = 0;
    // `withBar`: WS-225 (a), el Rack con la barra de bancos a la izquierda (el visor empieza después de ella). Sin
    // barra el reparto es el de siempre (WS-075 y WS-146).
    const auto plan = [&](bool withBar)
    {
        const auto avail = area.withTrimmedLeft(withBar ? bankBlockWidth(lm) : 0);
        const bool bankMode = withBar; // WS-225 (b): «Todos» usa la misma fila de seis; la vista general ocupa su sitio
        // Pasadas: si el contenido hace aparecer (o desaparecer) una barra, el tamaño útil cambia; si pasa a
        // desplazarse en horizontal, el viewport se estrecha para dejar fija la salida a su derecha (WS-146).
        for (int pass = 0; pass < 4; ++pass)
        {
            viewport_.setBounds(scrollH_ ? avail.withTrimmedRight(outW + lm.margin + lm.gap) : avail);
            viewW = viewport_.getMaximumVisibleWidth();
            viewH = viewport_.getMaximumVisibleHeight();
            if (viewW <= 0 || viewH <= 0)
                return false; // sin tamaño todavía (construcción): no hay nada que repartir
            const int planW = scrollH_ ? avail.getWidth() : viewW;
            if (bankMode)
            {
                const auto bg = layoutBankGrid(lm, viewW, viewH, outputs, bankSize_);
                grid_ = {};
                grid_.rows = 1;
                grid_.stripWidth = bg.stripWidth;
                grid_.rowHeight = bg.rowHeight;
                grid_.clientHeight = bg.clientHeight;
                grid_.contentHeight = bg.contentHeight;
                grid_.outputWidth = bg.outputWidth;
                grid_.strips = bg.strips;
                grid_.output = bg.output;
            }
            else
            {
                grid_ = layoutRackGrid(lm, planW, viewH, strips, outputs, touch);
            }
            if (grid_.scrollHorizontal != scrollH_)
            {
                scrollH_ = grid_.scrollHorizontal;
                continue;
            }
            content_.setSize(scrollH_ ? grid_.contentWidth : viewW, grid_.contentHeight);
            if (viewport_.getMaximumVisibleWidth() == viewW && viewport_.getMaximumVisibleHeight() == viewH)
                break;
        }
        return true;
    };
    if (!plan(false))
        return;
    const bool needBar = needsBankBar(grid_) && bankBarViable(lm, area.getWidth(), outputs, bankSize_);
    if (needBar && !plan(true))
        return;
    bankBarShown_ = needBar;
    bankMode_ = needBar && !todos;
    overviewMode_ = needBar && todos;
    bankId_ = chosen != nullptr ? chosen->id : std::string{};
    const bool rackVisible = viewport_.isVisible();
    bankBar_.setVisible(needBar && rackVisible);
    if (needBar)
    {
        bankBar_.setBounds(area.getX() + lm.margin, area.getY() + lm.gap, bankBarWidth(lm),
                           std::max(0, area.getHeight() - 2 * lm.gap));
        bankBar_.setBanks(banks_, bankId_);
    }
    if (scrollH_)
    {
        if (output_.getParentComponent() != this)
            addAndMakeVisible(output_);
        output_.setBounds(area.getX() + grid_.output.x, area.getY() + grid_.output.y, grid_.output.w, grid_.output.h);
        output_.setVisible(viewport_.isVisible());
    }
    else
    {
        if (output_.getParentComponent() != &content_)
            content_.addAndMakeVisible(output_);
        output_.setBounds(grid_.output.x, grid_.output.y, grid_.output.w, grid_.output.h);
    }
    holes_.clear();
    for (std::size_t i = 0; i < columns_.size(); ++i)
    {
        int slot = static_cast<int>(i);
        if (overviewMode_)
            slot = -1;
        else if (bankMode_)
        {
            slot = -1;
            const auto& slots = chosen->slots;
            const auto it = std::find(slots.begin(), slots.end(), columns_[i]->channelId());
            if (it != slots.end())
                slot = static_cast<int>(it - slots.begin());
        }
        if (slot < 0 || slot >= static_cast<int>(grid_.strips.size()))
        {
            columns_[i]->setVisible(false); // fuera del banco a la vista: la misma tira, en otro banco
            continue;
        }
        const auto& r = grid_.strips[static_cast<std::size_t>(slot)];
        columns_[i]->setVisible(true);
        columns_[i]->setWindowContext(grid_.clientHeight);
        columns_[i]->setBounds(r.x, r.y, r.w, r.h);
    }
    if (bankMode_ && chosen->kind == BankKind::Group)
        for (int j = 0; j < chosen->groupSlot; ++j)
            if (!chosen->slots[static_cast<std::size_t>(j)].isValid())
            {
                const auto& r = grid_.strips[static_cast<std::size_t>(j)];
                holes_.emplace_back(r.x, r.y, r.w, r.h);
            }
    overview_.setVisible(overviewMode_);
    if (overviewMode_)
    {
        const int w = std::max(0, grid_.output.x - lm.gap - lm.margin);
        overview_.setBounds(lm.margin, lm.gap, w, grid_.rowHeight);
        refreshOverview();
    }
    positionHighlight();
    content_.repaint();
    alignRackRows(columns_, output_, grid_.output.y); // WS-143
    if (bankBarShown_)
        updateBankActivity();
}

void RackView::refreshOverview()
{
    if (!overviewMode_)
        return;
    const auto& channels = source_.state().channels;
    overview_.setTiles(computeOverviewTiles(channels));
    for (const auto& ch : channels)
        if (auto* tile = overview_.tileView(ch.id))
        {
            TileData d;
            const auto meters = source_.meters(ch.id);
            d.in = meters.in;
            d.out = meters.out;
            d.held = peaks_.held(ch.id);
            d.mute = ch.mute;
            d.solo = ch.solo;
            d.active = ch.active;
            tile->setData(d);
        }
    overview_.setHeading(static_cast<int>(channels.size()), peaks_.count(channels));
}

void RackView::syncPeakSession()
{
    // `sessionId` no viaja en `RackChange`: se compara en cada pasada (también la de los medidores), así que una sesión
    // nueva con los mismos canales se nota aunque no cambie nada más. Un id vacío o ausente no borra nada.
    const auto& id = source_.state().sessionId;
    if (id.empty() || id == peakSession_)
        return;
    const bool another = !peakSession_.empty();
    peakSession_ = id;
    if (another)
    {
        peaks_.clear();
        bankHold_.clear();
        bankBar_.setOverviewAlert(0);
        refreshOverview();
    }
}

void RackView::updatePeakHolds()
{
    syncPeakSession();
    const auto& channels = source_.state().channels;
    bool changed = false;
    for (const auto& ch : channels)
        changed = peaks_.update(ch.id, source_.meters(ch.id)) || changed;
    if (changed || bankBarShown_)
        bankBar_.setOverviewAlert(peaks_.count(channels));
    if (overviewMode_ && viewport_.isVisible())
        refreshOverview();
}

void RackView::clearPeaks()
{
    peaks_.clear();
    bankBar_.setOverviewAlert(0);
    refreshOverview();
}

void RackView::jumpToChannel(ChannelId channel)
{
    const auto bank = bankIdForJump(banks_, channel);
    if (bank.empty())
        return;
    highlightId_ = channel;
    highlightUntilMs_ = steadyNowMs() + kHighlightMs;
    selectBank(bank);
}

void RackView::expireHighlight(std::int64_t nowMs)
{
    if (highlightId_.isValid() && nowMs >= highlightUntilMs_)
    {
        highlightId_ = ChannelId{};
        positionHighlight();
    }
}

void RackView::positionHighlight()
{
    juce::Rectangle<int> bounds;
    if (highlightId_.isValid() && !overviewMode_)
        for (auto& c : columns_)
            if (c->channelId() == highlightId_ && c->isVisible())
                bounds = c->getBounds();
    highlightFrame_.setVisible(!bounds.isEmpty());
    if (!bounds.isEmpty())
    {
        highlightFrame_.setBounds(bounds);
        highlightFrame_.toFront(false);
    }
}

void RackView::selectBank(const std::string& id)
{
    // WS-225 (a): un toque en la barra. No es routing: vale también con SHOW.
    if (findBank(banks_, id) == nullptr)
        return;
    bankWanted_ = id;
    if (uiPrefs_ != nullptr)
    {
        if (uiPrefs_->persistent())
            uiPrefs_->load();
        uiPrefs_->rackBank = id;
        uiPrefs_->save();
    }
    layoutContent();
}

void RackView::updateBankActivity()
{
    if (!bankBarShown_)
        return;
    const auto now = steadyNowMs();
    const auto& channels = source_.state().channels;
    bankBar_.setOverviewAlert(peaks_.count(channels)); // WS-225 (b)
    for (const auto& bank : banks_)
    {
        if (bank.kind == BankKind::All)
            continue;
        std::vector<float> peaks;
        for (const auto id : bank.channels())
            peaks.push_back(source_.meters(id).out.peakDb);
        auto& hold = bankHold_[bank.id];
        hold.update(maxPeakDb(peaks), now);
        bankBar_.setIndicator(bank, hold.shown(), marksOf(bank, channels));
    }
}

juce::Rectangle<int> RackView::rackArea() const
{
    auto area = getLocalBounds();
    area.removeFromTop(RackTopBar::preferredHeight(density_));
    area.removeFromTop(RackModeBar::preferredHeight(density_));
    return area;
}

void RackView::resized()
{
    auto area = getLocalBounds();
    top_.setBounds(area.removeFromTop(RackTopBar::preferredHeight(density_)));
    modeBar_.setBounds(area.removeFromTop(RackModeBar::preferredHeight(density_))); // WS-114 (b)
    syncPanicHiddenChip(); // WS-179 (b): después de la barra y la franja de modos (la franja propia cuelga de ésta)
    help_.rootResized();   // WS-154
    cutsPanel_.setBounds(getLocalBounds()); // WS-153 (c): cubre la ventana; la tarjeta se ancla al contador
    cutsPanel_.reposition(cutsAnchor());
    viewport_.setBounds(area);
    if (snapshots_)
        snapshots_->setBounds(area);
    if (mapping_)
        mapping_->setBounds(area); // WS-114 (d)
    if (channels_)
        channels_->setBounds(area); // WS-114 (c)
    if (chain_)
        chain_->setBounds(area);
    if (screen_)
        screen_->setBounds(area);
    if (plugins_)
        plugins_->setBounds(libraryBounds()); // WS-078: cajón a la derecha; WS-229 (a): o lateral de la pantalla
    if (choice_)
        choice_->setBounds(getLocalBounds());
    if (keyPanel_)
        keyPanel_->setBounds(getLocalBounds());
    if (routePanel_)
        routePanel_->setBounds(getLocalBounds());
    layoutContent();
}

RackView::MainView RackView::currentView() const noexcept
{
    if (pluginScreenVisible())
        return MainView::PluginScreen;
    if (pluginsVisible())
        return MainView::Plugins;
    if (chainVisible())
        return MainView::Chain;
    if (snapshotsVisible())
        return MainView::Snapshots;
    if (channelsVisible()) // WS-114 (c): Dispositivo es la antigua pantalla I/O
        return channels_->tab() == ChannelsTab::Device ? MainView::Io : MainView::Channels;
    if (mappingVisible())
        return MainView::Mapping; // WS-114 (d)
    return MainView::Rack;
}

void RackView::showView(MainView view)
{
    cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                        // (nunca queda un velo)
    if (view == MainView::PluginScreen)
        return; // sólo se abre con un plugin concreto (showPluginScreen)
    // WS-114 (b): cambiar de modo cierra la capa (con editor.hide, nunca editor.close) y abandona el «+» del panel.
    NavEffects fx;
    Mode target = Mode::Rack;
    switch (view)
    {
    case MainView::Chain:
        target = Mode::Chain;
        break;
    case MainView::Snapshots:
        target = Mode::Cues;
        break;
    case MainView::Io:
    case MainView::Channels:
        target = Mode::Channels; // WS-114 (c): la pantalla I/O es la subpestaña Dispositivo de Canales
        break;
    case MainView::Mapping:
        target = Mode::Mapping;
        break;
    default:
        break;
    }
    nav_ = goTo(nav_, target, fx);
    panelReturn_ = {};
    showPluginScreen(false);
    showChannels(false);
    showChain(false);
    showPlugins(false);
    showSnapshots(false);
    showMapping(false);
    switch (view)
    {
    case MainView::Mapping:
        showMapping(true);
        break;
    case MainView::Chain:
    {
        ChannelId first; // se prefiere el primer canal "grafo"
        for (const auto& c : source_.state().channels)
            if (c.shape != ChannelShape::Linear)
            {
                first = c.id;
                break;
            }
        showChain(true, first);
        break;
    }
    case MainView::Snapshots:
        showSnapshots(true);
        break;
    case MainView::Io:
        showChannels(true, ChannelsTab::Device);
        break;
    case MainView::Channels:
        showChannels(true, ChannelsTab::Channels);
        break;
    case MainView::Plugins:
        showPlugins(true);
        break;
    default:
        break;
    }
}

void RackView::revealChannel(ChannelId channel)
{
    showView(MainView::Rack);
    for (std::size_t i = 0; i < columns_.size() && i < source_.state().channels.size(); ++i)
        if (source_.state().channels[i].id == channel)
        {
            const auto m = metricsFor(density_);
            // Sin desplazamiento horizontal salvo en Táctil con una fila que no cabe (WS-146): ahí se trae la tira a la
            // vista.
            int x = 0;
            if (scrollH_)
                x = std::clamp(columns_[i]->getX() - m.margin, 0,
                               std::max(0, content_.getWidth() - viewport_.getMaximumVisibleWidth()));
            viewport_.setViewPosition(x, std::max(0, columns_[i]->getY() - m.gap));
            return;
        }
}

void RackView::showMode(Mode mode)
{
    cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                        // (nunca queda un velo)
    if (!canEnter(mode, source_.state().showMode))
    {
        // Ningún modo está hoy sin contenido (Canales llegó con el bloque c de WS-114); se conserva el aviso por si un
        // modo futuro se declara no disponible.
        showReason(utf8(modeLabel(mode)) + ": " + utf8(modeUnavailableReason(mode).c_str()));
        return;
    }
    if (onBeforeModeChange)
        onBeforeModeChange();
    const bool layerOpen = nav_.layer == Layer::Plugin || nav_.layer == Layer::Library;
    if (mode == nav_.mode && layerOpen)
    {
        closeLayer(); // pulsar el modo de origen cierra la capa y vuelve a él
        return;
    }
    if (mode == nav_.mode)
        return;
    switch (mode)
    {
    case Mode::Chain:
        showView(MainView::Chain);
        break;
    case Mode::Cues:
        showView(MainView::Snapshots);
        break;
    case Mode::Channels:
        showView(MainView::Channels);
        break;
    case Mode::Mapping:
        showView(MainView::Mapping);
        break;
    default:
        showView(MainView::Rack);
        break;
    }
}

bool RackView::closeLayer()
{
    if (librarySide_) // WS-229 (a): con el lateral abierto, cerrar la capa es cerrar el lateral
    {
        closeLibrarySide();
        return true;
    }
    if (nav_.layer == Layer::Plugin && screen_ && screen_->isVisible())
    {
        screen_->onClose();
        return true;
    }
    if (nav_.layer == Layer::Library && plugins_ && plugins_->isVisible())
    {
        plugins_->onClose();
        return true;
    }
    return false;
}

void RackView::setSettingsOpen(bool open)
{
    if (open)
        cutsPanel_.close(); // WS-153 (c): Ajustes abierta desde fuera (atajo, otra vía)
    if (settingsOpen_ == open)
        return;
    settingsOpen_ = open;
    modeBar_.setSettingsActive(open);
    syncScreens();
}

void RackView::setEditorCovered(bool covered)
{
    editorCovered_ = covered;
    if (screen_)
        screen_->setCovered(covered);
}

void RackView::setCompactModeBar(bool compact)
{
    modeBar_.setCompact(compact);
}

void RackView::showSnapshots(bool show)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && !snapshots_)
    {
        snapshots_ = std::make_unique<SnapshotsView>(source_);
        snapshots_->setStyle(theme_, density_);
        snapshots_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
        snapshots_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
        snapshots_->onClose = [this] { showSnapshots(false); };
        addChildComponent(*snapshots_);
        snapshots_->setBounds(rackArea());
    }
    if (!snapshots_)
        return;
    if (show)
    {
        leavePluginScreen();
        if (mapping_)
            mapping_->setVisible(false); // WS-114 (d)
        if (channels_)
            channels_->setVisible(false); // WS-114 (c)
        if (chain_)
            chain_->setVisible(false);
        if (plugins_)
            plugins_->setVisible(false);
        snapshots_->refresh();
    }
    snapshots_->setVisible(show);
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show)
        snapshots_->toFront(false);
}

void RackView::showMapping(bool show)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && !mapping_)
    {
        mapping_ = std::make_unique<MappingView>(source_);
        mapping_->setStyle(theme_, density_);
        mapping_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
        mapping_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
        mapping_->onOpenSettings = [this]
        {
            if (onMidiSettingsRequested)
                onMidiSettingsRequested();
            else if (onSettingsRequested)
                onSettingsRequested();
        };
        addChildComponent(*mapping_);
        mapping_->setBounds(rackArea());
    }
    if (!mapping_)
        return;
    if (show)
    {
        leavePluginScreen();
        if (snapshots_)
            snapshots_->setVisible(false);
        if (channels_)
            channels_->setVisible(false); // WS-114 (c)
        if (chain_)
            chain_->setVisible(false);
        if (plugins_)
            plugins_->setVisible(false);
        mapping_->refresh();
    }
    else
    {
        mapping_->cancelKeyCapture(); // una captura de tecla no sobrevive a salir del modo
    }
    mapping_->setVisible(show);
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show)
        mapping_->toFront(false);
}

void RackView::syncScreens()
{
    const bool snap = snapshotsVisible();
    const bool io = channelsVisible(); // WS-114 (c)
    const bool chain = chainShown();   // el componente: con el cajón encima la Cadena se sigue viendo detrás
    const bool plugins = pluginsVisible();
    const bool screen = pluginScreenVisible();
    const bool mapping = mappingVisible(); // WS-114 (d)
    const bool rackShown = !snap && !io && !chain && !screen && !mapping;
    viewport_.setVisible(rackShown);                 // WS-078: la biblioteca es un cajón, el Rack se ve
    bankBar_.setVisible(rackShown && bankBarShown_); // WS-225 (a)
    if (output_.getParentComponent() == this)
        output_.setVisible(rackShown); // WS-146: con la salida fija fuera del viewport
    // WS-114 (b): el modo es el de la vista que se ve; con una capa abierta y ninguna vista debajo (el panel de un
    // plugin tapa el Rack y la Cadena) se conserva el modo de origen que anotó `nav_` al abrirla.
    if (chain)
        nav_.mode = Mode::Chain;
    else if (snap)
        nav_.mode = Mode::Cues;
    else if (mapping)
        nav_.mode = Mode::Mapping;
    else if (io)
        nav_.mode = Mode::Channels;
    else if (!screen && !plugins)
        nav_.mode = Mode::Rack;
    if (screen)
        nav_.layer = Layer::Plugin;
    else if (plugins)
        nav_.layer = Layer::Library;
    else
        nav_.layer = settingsOpen_ ? Layer::Settings : Layer::None;
    if (!screen)
        nav_.plugin = {};
    modeBar_.setActiveMode(isModeAvailable(nav_.mode) ? std::optional<Mode>(nav_.mode) : std::nullopt);
    modeBar_.setLibraryActive(plugins); // CA-b6
}

void RackView::showChain(bool show, ChannelId channel)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && !chain_)
    {
        chain_ = std::make_unique<ChainView>(source_);
        chain_->setStyle(theme_, density_);
        chain_->setShowThumbnails(showThumbnails_); // la Cadena v2 respeta la preferencia
        if (uiPrefs_ != nullptr)                    // WS-210: botón «Miniaturas» (apagado si nunca se pulsó)
            chain_->setChainThumbnails(uiPrefs_->chainThumbnails.value_or(false));
        chain_->onThumbsToggled = [this](bool on) { saveChainThumbnails(on); };
        chain_->onResult = [this](CommandResult r, const juce::String& okText)
        { report(r, okText, chain_ != nullptr && chain_->resultExplained()); };
        chain_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
        chain_->onClose = [this] { showChain(false); };
        chain_->onRequestAddPlugin = [this](ChannelId channel, std::optional<PluginPlace> place)
        { requestAddPluginFromChain(channel, place); };
        chain_->onRequestEffectBus = [this](ChannelId channel) { requestEffectBusFromChain(channel); };
        chain_->onOpenPlugin = [this](PluginId plugin) { openPluginFromChain(plugin); };
        chain_->onToggleEye = [this](PluginId plugin)
        {
            touchPlugin(plugin); // WS-209 (a)
            toggleFloatingEditor(plugin);
        }; // WS-155
        chain_->onPluginSelected = [this](PluginId plugin) { touchPlugin(plugin); }; // WS-209 (a)
        chain_->setFloating(&floats_.set());
        addChildComponent(*chain_);
        chain_->setBounds(rackArea());
    }
    if (!chain_)
        return;
    if (show)
    {
        leavePluginScreen();
        if (mapping_)
            mapping_->setVisible(false); // WS-114 (d)
        if (snapshots_)
            snapshots_->setVisible(false);
        if (channels_)
            channels_->setVisible(false); // WS-114 (c)
        if (plugins_)
            plugins_->setVisible(false);
        if (channel.isValid())
            chain_->setChannel(channel);
        else
            chain_->refresh();
    }
    chain_->setVisible(show);
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show)
    {
        chain_->toFront(false);
        if (isShowing())
            chain_->grabKeyboardFocus(); // Esc cancela una conexión a medias
    }
}

void RackView::requestEffectBusFromChain(ChannelId channel)
{
    if (library_ == nullptr)
    {
        showReason(tr("app.rack.library.offline"));
        return;
    }
    nav_.mode = Mode::Chain; // el origen del cajón es la Cadena: al elegir o salir se vuelve a ella
    PluginLibraryView::PickTarget target;
    target.channel = channel;
    target.newEffectBus = true;
    showPlugins(true, target);
}

void RackView::requestAddPluginFromChain(ChannelId channel, std::optional<PluginPlace> place)
{
    if (library_ == nullptr)
    {
        report(source_.addPlugin(channel, i18n::tr("app.default.newPlugin")),
               tr("app.rack.toast.pluginAdded")); // desde la Cadena se vuelve a ella (WS-044 b)
        return;
    }
    int gap = 0;
    const ChannelView* view = nullptr;
    for (const auto& c : source_.state().channels)
        if (c.id == channel)
        {
            gap = static_cast<int>(c.slots.size());
            view = &c;
        }
    const auto gapAfter = [&](PluginId plugin)
    {
        if (view != nullptr)
            for (std::size_t i = 0; i < view->slots.size(); ++i)
                if (view->slots[i].id == plugin)
                    return static_cast<int>(i) + 1;
        return gap;
    };
    // Un canal lineal se rellena por huecos (como siempre); en uno con ramas el plugin entra con `place` (WS-203): el
    // motor lo conecta y, si hace falta, crea la unión. Sin `place` y sin plugin seleccionado, el motor lo deja antes
    // del fader: nunca queda suelto.
    const bool linear = chain_ == nullptr || chain_->state().shape == ChannelShape::Linear;
    std::optional<PluginPlace> pickPlace;
    if (place && place->kind == PluginPlace::Kind::ParallelWith)
        pickPlace = place;
    else if (place && place->kind == PluginPlace::Kind::After)
    {
        // CA-b6: el plugin nuevo va detrás del nodo elegido.
        if (linear && place->anchor.kind == EndpointKind::Plugin)
            gap = gapAfter(PluginId{place->anchor.number});
        else
            pickPlace = place;
    }
    else if (chain_)
    {
        // CA-b6: sin colocación, detrás del nodo seleccionado de la Cadena (si es un plugin de ese canal); si no hay
        // selección, al final de la cadena del canal (o antes del fader en un canal con ramas).
        const auto selected = chain_->selectedNode();
        if (nodeSpace(selected) == NodeSpace::Plugin)
        {
            const PluginId plugin{nodeNumber(selected)};
            if (view != nullptr && std::any_of(view->slots.begin(), view->slots.end(),
                                               [plugin](const SlotView& s) { return s.id == plugin; }))
            {
                if (linear)
                    gap = gapAfter(plugin);
                else
                    pickPlace = PluginPlace{PluginPlace::Kind::After, Endpoint{EndpointKind::Plugin, plugin.value}};
            }
        }
    }
    nav_.mode = Mode::Chain; // el origen del cajón es la Cadena: al elegir o salir se vuelve a ella
    showPlugins(true, PluginLibraryView::PickTarget{channel, gap, PluginId{}, pickPlace});
}

void RackView::openPluginFromChain(PluginId plugin)
{
    nav_.mode = Mode::Chain; // el panel es una capa sobre la Cadena: Atrás vuelve a ella
    showPluginScreen(true, plugin);
}

void RackView::setPluginLibrary(IPluginLibrarySource* library, std::filesystem::path prefsDir)
{
    if (library_ != nullptr)
        library_->setLibraryListener({});
    plugins_.reset(); // guarda referencias a la biblioteca y a las preferencias anteriores
    library_ = library;
    prefs_ = std::make_unique<LibraryPrefs>(std::move(prefsDir));
    prefs_->load();
    templates_ = std::make_unique<TemplateStore>(prefs_->persistent() ? prefs_->file().parent_path()
                                                                      : std::filesystem::path{}); // WS-083
    templates_->load();
    if (screen_)
        screen_->setLibraryPrefs(prefs_.get()); // WS-074: perfil de parámetros clave en la pantalla de plugin
    pushPrefsToColumns();                       // WS-075: y en las tarjetas de las tiras
    if (library_ != nullptr)
        library_->setLibraryListener(
            [this]
            {
                if (plugins_ && plugins_->isVisible())
                    plugins_->refresh();
            });
    syncScreens();
}

void RackView::requestAddPlugin(ChannelId channel)
{
    if (library_ == nullptr)
    {
        // WS-092: sin biblioteca, el plugin recién añadido también abre su pantalla (con el editor)
        pendingAdd_.active = true;
        pendingAdd_.channel = channel;
        pendingAdd_.before = slotIdsOf(channel);
        pendingAdd_.untilMs = juce::Time::getMillisecondCounter() + 5000;
        const auto result = source_.addPlugin(channel, i18n::tr("app.default.newPlugin"));
        report(result, tr("app.rack.toast.pluginAdded"));
        if (result != CommandResult::Ok)
            pendingAdd_ = {};
        else
            checkOpenOnAdd();
        return;
    }
    int gap = 0;
    for (const auto& c : source_.state().channels)
        if (c.id == channel)
            gap = static_cast<int>(c.slots.size());
    showPlugins(true, PluginLibraryView::PickTarget{channel, gap});
}

void RackView::touchPlugin(PluginId plugin)
{
    if (!plugin.isValid())
        return;
    lastTouched_.syncSession(source_.state().sessionId);
    for (const auto& c : source_.state().channels)
        for (const auto& s : c.slots)
            if (s.id == plugin)
            {
                lastTouched_.touch(c.id, plugin);
                return;
            }
}

void RackView::openChannelPanel(ChannelId channel)
{
    const auto plugin = pluginForQuickOpen(source_.state(), channel, lastTouched_.lastFor(channel));
    if (plugin)
    {
        showPluginScreen(true, *plugin); // el mismo camino que el toque en una tarjeta (origen: el modo actual)
        return;
    }
    // WS-226: canal vacío: su pantalla en estado vacío («Sin plugins»), con «+ Añadir plugin» (con SHOW, sólo el
    // motivo)
    for (const auto& c : source_.state().channels)
        if (c.id == channel)
        {
            showPluginScreen(true, PluginId{}, channel);
            return;
        }
}

void RackView::requestReplacePlugin(PluginId plugin)
{
    const auto& st = source_.state();
    for (const auto& c : st.channels)
        for (std::size_t i = 0; i < c.slots.size(); ++i)
            if (c.slots[i].id == plugin)
            {
                if (st.showMode)
                {
                    report(CommandResult::Locked);
                    return;
                }
                if (library_ == nullptr)
                {
                    showReason(tr("app.rack.library.offline"));
                    return;
                }
                showPlugins(true, PluginLibraryView::PickTarget{c.id, static_cast<int>(i), plugin});
                return;
            }
    report(CommandResult::NotFound);
}

void RackView::leavePluginScreen()
{
    closeLibrarySide(false); // WS-229 (a)
    if (screen_ && screen_->isVisible())
    {
        screen_->releaseEditor();
        screen_->setVisible(false);
    }
}

void RackView::showPluginScreen(bool show, PluginId plugin, ChannelId emptyChannel)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && !screen_)
    {
        screen_ = std::make_unique<PluginScreen>(source_);
        screen_->setStyle(theme_, density_);
        screen_->setLibraryPrefs(prefs_.get());      // WS-074
        screen_->setFloatingEditors(&floats_);       // WS-113
        screen_->setShowThumbnails(showThumbnails_); // WS-209 (c)
        if (uiPrefs_ != nullptr)
            screen_->setSideCollapsed(uiPrefs_->pluginSideCollapsed.value_or(false));
        screen_->onSideCollapsedChanged = [this](bool collapsed) { saveSideCollapsed(collapsed); };
        screen_->onChannelCollapsedChanged = [this](bool collapsed) { saveChannelCollapsed(collapsed); };
        screen_->onFaderSizeChanged = [this](bool touch, int size) { saveFaderSize(touch, size); }; // WS-219 (a)
        if (uiPrefs_ != nullptr)
        {
            screen_->setChannelCollapsed(uiPrefs_->pluginChannelCollapsed.value_or(false));
            screen_->setFaderSizes(uiPrefs_->pluginFaderSizeNormal.value_or(0),
                                   uiPrefs_->pluginFaderSizeTouch.value_or(0));
        }
        screen_->setEditorOwnership(ownership_.get()); // WS-123
        screen_->onAddAfter = [this]
        {
            if (!screen_)
                return;
            if (screen_->emptyMode())
                requestAddInEmptyChannel(screen_->emptyChannel()); // WS-226
            else
                requestAddAfter(screen_->plugin());
        };
        screen_->onLibraryDismissed = [this] { closeLibrarySide(false); }; // WS-229 (a)
        screen_->onCloseAllFloating = [this] { closeAllFloatingWindows(); };
        screen_->onFloatChanged = [this]
        {
            for (auto& c : columns_)
                c->setFloating(&floats_.set());
            for (auto& c : columns_)
                c->cards().refresh();
        };
        screen_->onResult = [this](CommandResult r, const juce::String& okText)
        {
            // El rechazo ya lo explica la propia pantalla (describeResult en su estado); aquí sólo el texto de OK.
            if (r == CommandResult::Ok && okText.isNotEmpty())
                showStatus(okText);
        };
        screen_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
        screen_->onNavigated = [this](PluginId id) { touchPlugin(id); }; // WS-209 (a): ◀ ▶, pestañas, selector de canal
        screen_->onClose = [this]
        {
            const auto origin = nav_.mode; // WS-114 (b): Atrás vuelve al modo de origen (Rack o Cadena)
            showPluginScreen(false);
            returnToOrigin(origin);
        };
        addChildComponent(*screen_);
        screen_->setBounds(rackArea());
        screen_->setCovered(editorCovered_); // un panel que nace con una capa encima no abre el editor todavía
        if (onPluginScreenCreated)
            onPluginScreenCreated(*screen_);
    }
    if (!screen_)
        return;
    if (show)
    {
        closeLibrarySide(false); // WS-229 (a): entrar en otro plugin cierra el lateral sin reabrir el editor anterior
        // WS-114 (b): el panel es una capa sobre el modo de origen (`nav_.mode`, sincronizado con la vista que se ve)
        NavEffects fx;
        nav_ = openPlugin(nav_, plugin, fx);
        if (mapping_)
            mapping_->setVisible(false); // WS-114 (d)
        if (snapshots_)
            snapshots_->setVisible(false);
        if (channels_)
            channels_->setVisible(false); // WS-114 (c)
        if (chain_)
            chain_->setVisible(false);
        if (plugins_)
            plugins_->setVisible(false);
        // WS-113: el panel es una capa sobre el modo de origen (ADR-0012); se anota para volver a él
        screen_->setOrigin(panelOriginFor(nav_.mode));
        touchPlugin(plugin); // WS-209 (a): mostrarlo en la pantalla es tocarlo, venga de donde venga
        screen_->setVisible(true);
        if (!plugin.isValid() && emptyChannel.isValid())
            screen_->showEmptyChannel(emptyChannel); // WS-226
        else
            screen_->showPlugin(plugin); // si ya no existe, la pantalla llama a onClose y vuelve al Rack
    }
    else
    {
        closeLibrarySide(false); // WS-229 (a)
        screen_->releaseEditor();
        screen_->setVisible(false);
    }
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show && screen_->isVisible())
    {
        screen_->toFront(false);
        if (isShowing())
            screen_->grabKeyboardFocus(); // Esc vuelve al Rack
    }
}

void RackView::createPluginsView()
{
    plugins_ = std::make_unique<PluginLibraryView>(source_, *library_, *prefs_);
    plugins_->setStyle(theme_, density_);
    plugins_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
    plugins_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
    plugins_->onFoldersRequested = [this]
    {
        if (onPluginFoldersRequested)
            onPluginFoldersRequested();
    };
    plugins_->onClose = [this]
    {
        if (librarySide_) // WS-229 (a): «✕», Esc o tocar fuera cierran el lateral sin añadir
        {
            closeLibrarySide();
            return;
        }
        const auto origin = nav_.mode;
        const auto panel = panelReturn_;
        panelReturn_ = {};
        showPlugins(false);
        if (panel.active)
        {
            // WS-113: se canceló el «+» del panel: se vuelve al panel del plugin que estaba activo, sobre el mismo
            // modo de origen
            nav_.mode = panel.origin;
            if (panel.plugin.isValid())
                showPluginScreen(true, panel.plugin);
            else
                showPluginScreen(true, PluginId{}, panel.channel); // WS-226: vuelve al estado vacío del canal
        }
        else if (origin == Mode::Chain)
        {
            showChain(true);
            if (chain_)
                chain_->cancelAddPlugin();
        }
    };
    plugins_->onPicked = [this]
    {
        if (librarySide_)
        {
            // WS-229 (a): se añadió desde el lateral: se cierra (sin reabrir el editor del plugin anterior) y se entra
            // en el plugin nuevo dentro de la misma pantalla, que nunca se cierra
            closeLibrarySide(false);
            pendingAdd_.active = true;
            pendingAdd_.channel = pickChannel_;
            pendingAdd_.before = pickBefore_;
            pendingAdd_.untilMs = juce::Time::getMillisecondCounter() + 5000;
            pickAdds_ = false;
            checkOpenOnAdd();
            if (pendingAdd_.active && screen_) // el motor aún no publicó el plugin nuevo: el editor actual vuelve
                screen_->resumeEditor();
            return;
        }
        // Desde la Cadena (y no desde el «+» del panel) se vuelve a la Cadena con el plugin seleccionado.
        const bool back = nav_.mode == Mode::Chain && !panelReturn_.active;
        showPlugins(false);
        // WS-092: entrar en la pantalla del plugin recién añadido (con su editor). Desde la Cadena se conserva el
        // flujo de WS-044 (b): vuelve a la Cadena con el plugin seleccionado.
        if (pickAdds_ && !back)
        {
            pendingAdd_.active = true;
            pendingAdd_.channel = pickChannel_;
            pendingAdd_.before = pickBefore_;
            pendingAdd_.untilMs = juce::Time::getMillisecondCounter() + 5000;
            pickAdds_ = false;
        }
        if (back)
        {
            showChain(true);
            if (chain_)
                chain_->finishAddPlugin();
        }
        checkOpenOnAdd(); // WS-092: si el motor ya lo publicó
    };
    plugins_->setShowThumbnails(showThumbnails_);
    wirePluginsForTemplates(); // WS-083
    addChildComponent(*plugins_);
    plugins_->setBounds(libraryBounds());
}

juce::Rectangle<int> RackView::libraryBounds() const
{
    if (librarySide_ && screen_)
        return screen_->librarySideBounds() + screen_->getPosition();
    return drawerBounds();
}

void RackView::openLibrarySide(PluginLibraryView::PickTarget target)
{
    if (!plugins_)
        createPluginsView();
    librarySide_ = true;
    plugins_->showTab(PluginLibraryView::Tab::Plugins);
    plugins_->setPickTarget(target);
    pickAdds_ = !target.replace.isValid() && !target.newEffectBus;
    pickChannel_ = target.channel;
    pickBefore_ = slotIdsOf(pickChannel_);
    plugins_->refresh();
    plugins_->setBounds(libraryBounds());
    plugins_->setVisible(true);
    screen_->setLibraryOpen(true); // oculta el editor nativo (editor.hide) y recoge el toque fuera
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    plugins_->toFront(false);
    if (isShowing())
        plugins_->grabKeyboardFocus();
}

void RackView::closeLibrarySide(bool restoreEditor)
{
    if (!librarySide_)
        return;
    librarySide_ = false;
    pickAdds_ = false;
    if (plugins_)
        plugins_->setVisible(false);
    if (screen_)
        screen_->setLibraryOpen(false, restoreEditor);
    syncScreens();
    if (restoreEditor && screen_ && screen_->isVisible() && isShowing())
        screen_->grabKeyboardFocus();
}

void RackView::showPlugins(bool show, std::optional<PluginLibraryView::PickTarget> target)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && source_.state().showMode)
    {
        // WS-114 (b), ADR-0012 invariante 5: el cajón de la biblioteca no se abre con SHOW (AddPlugin está bloqueado).
        report(CommandResult::Locked);
        return;
    }
    if (show && library_ == nullptr)
    {
        showReason(tr("app.rack.library.offline"));
        return;
    }
    if (show && target && panelReturn_.active && screen_ && screen_->isVisible())
    {
        // WS-229 (a): pedida desde la pantalla de plugin («+» de la cadena o del canal vacío): lateral dentro de ella
        panelReturn_ = {};
        openLibrarySide(*target);
        return;
    }
    if (show && !plugins_)
        createPluginsView();
    if (!plugins_)
        return;
    if (show)
    {
        leavePluginScreen();
        if (mapping_)
            mapping_->setVisible(false); // WS-114 (d)
        if (snapshots_)
            snapshots_->setVisible(false);
        if (channels_)
            channels_->setVisible(false); // WS-114 (c)
        // CA-b6: el cajón desde la Cadena (o desde el «+» de un panel abierto sobre la Cadena) se dibuja SOBRE la
        // Cadena, que sigue a la vista detrás, como el Rack detrás del cajón; no es una pantalla aparte.
        if (chain_)
            chain_->setVisible(nav_.mode == Mode::Chain);
        NavEffects
            fx; // WS-114 (b): el cajón es una capa sobre el modo de origen; con un panel abierto se oculta su editor
        nav_ = openLibrary(nav_, target ? target->channel : ChannelId{}, false, fx);
        plugins_->showTab(PluginLibraryView::Tab::Plugins);
        plugins_->setPickTarget(target);
        pickAdds_ = target && !target->replace.isValid() && !target->newEffectBus; // WS-092
        if (pickAdds_)
        {
            pickChannel_ = target->channel;
            pickBefore_ = slotIdsOf(pickChannel_);
        }
        plugins_->refresh();
    }
    const bool wasVisible = plugins_->isVisible();
    plugins_->setVisible(show);
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show)
    {
        plugins_->toFront(false);
        if (!wasVisible && animate_ && !reduceMotion_)
        {
            // WS-078: entra por la derecha en 120 ms (0 con «Reducir movimiento» y en vistas estáticas).
            const auto drawer = drawerBounds();
            plugins_->setBounds(drawer.withX(drawer.getRight()));
            juce::Desktop::getInstance().getAnimator().animateComponent(plugins_.get(), drawer, 1.0f,
                                                                        kDrawerTransitionMs, false, 1.0, 1.0);
        }
        else
            plugins_->setBounds(drawerBounds());
    }
}

juce::Rectangle<int> RackView::drawerBounds() const
{
    auto area = getLocalBounds();
    area.removeFromTop(top_.getHeight());
    area.removeFromTop(modeBar_.getHeight()); // WS-114 (b): la franja de modos queda visible sobre el cajón
    const int width = libraryDrawerWidth(area.getWidth(), density_ == Density::Touch);
    return area.removeFromRight(width);
}

std::string RackView::runPluginsAction(const juce::StringArray& parts)
{
    if (library_ == nullptr)
        return "sin biblioteca";
    if (!pluginsVisible())
        showPlugins(true);
    if (!plugins_)
        return "sin biblioteca";
    auto& pv = *plugins_;
    const auto sub = parts[1];
    const auto arg = parts.size() >= 3 ? parts[2] : juce::String();
    if (sub == "search")
        pv.setQuery(arg);
    else if (sub == "format")
    {
        const auto f = parsePluginFormat(arg.toStdString());
        if (!f)
            return "formato desconocido";
        pv.toggleFormat(*f);
    }
    else if (sub == "vendor")
        pv.toggleVendor(arg.toStdString());
    else if (sub == "category")
        pv.toggleCategory(arg.toStdString());
    else if (sub == "fav")
        pv.toggleFavoritesFilter();
    else if (sub == "recent")
        pv.toggleRecentFilter();
    else if (sub == "clear")
        pv.clearFilters();
    else if (sub == "tab")
        pv.showTab(arg == "failed" ? PluginLibraryView::Tab::Failed : PluginLibraryView::Tab::Plugins);
    else if (sub == "select")
        pv.selectRow(arg.getIntValue() - 1);
    else if (sub == "star")
        pv.toggleFavoriteRow(arg.getIntValue() - 1);
    else if (sub == "pick")
        pv.chooseSelected();
    else if (sub == "channel")
        pv.stepBrowseChannel(arg.getIntValue());
    else if (sub == "scan")
        pv.startScan(false);
    else if (sub == "scanall")
        pv.startScan(true);
    else if (sub == "cancel")
        pv.cancelScan();
    else if (sub == "retry")
        pv.retryRow(arg.getIntValue() - 1);
    else if (sub == "scroll")
        pv.scrollListTo(arg.getIntValue() - 1);
    else if (sub == "tick")
    {
        // Avanza el escaneo simulado sin depender del reloj real: pasos de 100 ms sobre el tiempo de la UI.
        const double elapsed = static_cast<double>(juce::Time::getMillisecondCounter() - startMs_) / 1000.0;
        tickClock_ = std::max(tickClock_, elapsed);
        for (double left = arg.getDoubleValue(); left > 1e-9; left -= 0.1)
        {
            tickClock_ += std::min(left, 0.1);
            source_.update(tickClock_);
        }
        pv.refresh();
    }
    else
        return "accion desconocida";
    return "ok";
}

void RackView::setDeviceScanner(std::shared_ptr<DeviceScanner> scanner)
{
    scanner_ = std::move(scanner);
}

void RackView::showIo(bool show)
{
    // WS-114 (c): la pantalla I/O ya no es una vista propia. Abrirla es abrir Canales › Dispositivo; cerrarla (que es
    // lo que hacen los demás cambios de vista para apartarla) oculta todo el modo Canales.
    if (show)
        showChannels(true, ChannelsTab::Device);
    else
        showChannels(false);
}

void RackView::showChannels(bool show, std::optional<ChannelsTab> tab)
{
    if (show)
        cutsPanel_.close(); // WS-153 (c): el panel de cortes se cierra siempre que se abre otra capa o cambia el modo
                            // (nunca queda un velo)
    if (show && !channels_)
    {
        channels_ = std::make_unique<ChannelsView>(source_, scanner_);
        installPatchRejectedListener(); // el constructor de Canales se registró; el Rack vuelve a ser quien avisa
        channels_->setStyle(theme_, density_);
        channels_->onResult = [this](CommandResult r, const juce::String& okText) { report(r, okText); };
        channels_->onStatus = [this](const juce::String& text, NoticeClass cls) { routeNotice(text, cls); };
        channels_->onOpenChain = [this](ChannelId channel)
        {
            showMode(Mode::Chain);
            if (chain_)
                chain_->setChannel(channel); // «Editar envíos en la Cadena»: la Cadena del canal de la ficha
        };
        channels_->onSaveDiagnosticsAs = [this]
        {
            if (onSaveDiagnosticsAs)
                onSaveDiagnosticsAs();
            else
                report(CommandResult::Unsupported, {});
        };
        addChildComponent(*channels_);
        channels_->setBounds(rackArea());
    }
    if (!channels_)
        return;
    if (show)
    {
        leavePluginScreen();
        if (mapping_)
            mapping_->setVisible(false); // WS-114 (d)
        if (snapshots_)
            snapshots_->setVisible(false);
        if (chain_)
            chain_->setVisible(false);
        if (plugins_)
            plugins_->setVisible(false);
        channels_->setBounds(rackArea());
        if (tab)
            channels_->setTab(*tab); // WS-150: setTab ya refresca, recoloca y lanza la enumeración; no se repite
        else
            channels_->refresh();
    }
    channels_->setVisible(show);
    if (menuPreview_)
        showMenuPreview(PluginId{});
    syncScreens();
    if (show)
    {
        channels_->toFront(false);
        if (!tab && channels_->tab() == ChannelsTab::Device) // con `tab`, setTab ya la lanzó (WS-150)
            channels_->ensureDevice().ensureScanned(); // lanza la enumeración en su hilo (salvo con SHOW) y vuelve
    }
}

void RackView::paint(juce::Graphics& g)
{
    g.fillAll(theme_.background());
}

void RackView::mouseDrag(const juce::MouseEvent& e)
{
    // Scroll con dos dedos: cuando hay dos fuentes arrastrando, el movimiento de la primera desplaza el viewport.
    if (juce::Desktop::getInstance().getNumDraggingMouseSources() < 2)
        return;
    if (e.source.getIndex() != 0)
        return;
    const auto p = e.getScreenPosition();
    if (panning_)
        viewport_.setViewPosition(viewport_.getViewPosition() - (p - lastPan_));
    panning_ = true;
    lastPan_ = p;
}

void RackView::mouseUp(const juce::MouseEvent&)
{
    panning_ = false;
}

// ---- WS-153 (fase c): panel de cortes de audio ---------------------------------------------------------------------

juce::Rectangle<int> RackView::cutsAnchor() const
{
    // WS-253 (ronda 6, N13): la tarjeta cuelga POR DEBAJO de la franja de modos (el ancla llega hasta su borde
    // inferior), así no pisa ningún botón de la barra superior ni de la franja; sí puede tapar la parte alta de las
    // tiras (N8).
    const auto area = top_.cutsArea();
    juce::Rectangle<int> anchor;
    if (area.isEmpty()) // WS-159 (b): sin contador (audio cerrado y 0 cortes) el panel se ancla al borde derecho de la
                        // barra
        anchor = {top_.getRight() - 1, top_.getY(), 1, top_.getHeight()};
    else
        anchor = area.translated(top_.getX(), top_.getY());
    if (modeBar_.isVisible() && modeBar_.getHeight() > 0)
        anchor.setBottom(std::max(anchor.getBottom(), modeBar_.getBottom()));
    return anchor;
}

void RackView::syncCutsPanel()
{
    const auto& st = source_.state();
    auto summary = st.io.cuts;
    summary.total = st.io.xruns; // un único número, el de la barra
    CortesContext ctx;
    ctx.backend = st.io.backend;
    ctx.engine = st.io.engine;
    ctx.showMode = st.showMode;
    // El consejo habla del dispositivo abierto: búfer y tasa del motor (`engine.audio`), no los de la sesión.
    ctx.bufferSize = st.io.engineBufferSize > 0 ? st.io.engineBufferSize : st.bufferSize;
    ctx.bufferSizes = st.io.bufferSizes;
    ctx.sampleRate = st.io.engineSampleRate > 0.0 ? st.io.engineSampleRate : st.sampleRate;
    cutsPanel_.setState(summary, ctx);
}

void RackView::openCutsPanel(std::string_view tabId)
{
    if (cutsPanel_.isOpen())
        return;
    // Sin la parte de avisos el indicador no abre nada si el audio no da medida (como el contador de siempre).
    if (!top_.cutsVisible() && !cutsPanel_.alertsPart())
        return;
    syncCutsPanel();
    cutsPanel_.setLog(source_.cutsLog());
    cutsPanel_.setBounds(getLocalBounds());
    cutsPanel_.open(cutsAnchor(), tabId);
    top_.cutsCounter().setOpen(true);
    if (help_.isVisible())
        help_.toFront(false);
}

void RackView::setAlerts(const AlertsState& state)
{
    alertsState_ = state;
    top_.setAlerts(state);
}

void RackView::enableAlertsPart(bool enabled)
{
    cutsPanel_.setAlertsPart(enabled);
}

void RackView::setAlertRows(std::vector<NoticePanelRow> rows)
{
    cutsPanel_.setAlertRows(std::move(rows));
}

void RackView::openAlertsPart()
{
    if (!cutsPanel_.alertsPart())
        return;
    if (cutsPanel_.isOpen())
    {
        cutsPanel_.setTab(CortesPanel::kAlertsTabId);
        return;
    }
    openCutsPanel(CortesPanel::kAlertsTabId);
}

void RackView::openCutsPanelOn(std::string_view tabId)
{
    if (!cutsPanel_.isOpen())
    {
        syncCutsPanel();
        cutsPanel_.setLog(source_.cutsLog());
        cutsPanel_.setBounds(getLocalBounds());
        cutsPanel_.open(cutsAnchor());
        top_.cutsCounter().setOpen(true); // el indicador siempre está (también sin medida de audio)
        if (help_.isVisible())
            help_.toFront(false);
    }
    cutsPanel_.setTab(tabId);
}

void RackView::attachExtensions()
{
    extensions_->attach(*extensionContext_); // la ayuda entra antes de crear ninguna vista
    refreshExtensions();
}

void RackView::refreshExtensions()
{
    extensions_->redecideHidden(); // WS-269: la llamada explícita de la app sí puede ocultar o mostrar
    cutsPanel_.setExtensionTabs(ext::cutsTabSpecs(*extensions_, *extensionContext_));
}

void RackView::toggleCutsPanel()
{
    if (cutsPanel_.isOpen())
    {
        cutsPanel_.close();
        return;
    }
    // Lo que enciende el indicador decide la parte: avisos si los hay (o si no hay medida de audio), cortes si no.
    const bool alertsFirst = cutsPanel_.alertsPart() && (alertsState_.count > 0 || !top_.cutsVisible());
    openCutsPanel(alertsFirst ? CortesPanel::kAlertsTabId : std::string_view{});
}

std::optional<juce::Rectangle<int>> RackView::dockedEditorGap() const
{
    if (!screen_ || !screen_->isVisible() || screen_->hiddenByCover() || !screen_->editorBodyActive())
        return std::nullopt;
    const auto body = screen_->bodyBounds();
    if (body.isEmpty())
        return std::nullopt;
    return getLocalArea(screen_.get(), body);
}

void RackView::installPatchRejectedListener()
{
    source_.setPatchRejectedListener(
        [this](const PatchRejection& rejection)
        {
            showStatus(juce::String::fromUTF8(patchRejectedText(source_.state(), rejection).c_str()),
                       FloatNoticeKind::Error);
            if (channels_)
                channels_->refresh();
        });
}

void RackView::showStatus(const juce::String& text, FloatNoticeKind kind)
{
    if (kind == FloatNoticeKind::Info)
        confirm(text);
    else
        showReason(text, kind == FloatNoticeKind::Error ? ReasonKind::Error : ReasonKind::Warning);
}

void RackView::routeNotice(const juce::String& text, NoticeClass cls)
{
    // WS-253 (a): las vistas internas dan clase a cada texto en su origen; aquí se reparte según `channelFor`.
    switch (cls)
    {
    case NoticeClass::Confirmation:
        confirm(text);
        break;
    case NoticeClass::CommandError:
        showReason(text, ReasonKind::Error);
        break;
    case NoticeClass::GestureHint:
        showReason(text, ReasonKind::Hint);
        break;
    case NoticeClass::Event:
    case NoticeClass::Failure:
        if (onEvent && text.isNotEmpty())
            onEvent(text.toStdString(), cls == NoticeClass::Failure);
        else
            showReason(text, ReasonKind::Warning); // sin ventana que tenga lista (Rack suelto): nunca se pierde
        break;
    }
}

void RackView::confirm(const juce::String& text)
{
    // WS-253 (a): avisar de lo que acabas de hacer duplica lo que ya ves. PUNTO ÚNICO donde la parte b decidirá las
    // excepciones; mientras tanto no se muestra en ningún sitio.
    if (text.isNotEmpty())
        trace(text, FloatNoticeKind::Info, false);
}

void RackView::trace(const juce::String& text, FloatNoticeKind kind, bool shown)
{
    noticeTrace_.push_back({text.toStdString(), kind, shown});
    if (noticeTrace_.size() > 256)
        noticeTrace_.erase(noticeTrace_.begin());
}

void RackView::showReason(const juce::String& text, ReasonKind kind)
{
    if (text.isEmpty())
        return;
    const auto now = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
    if (reason_.post(text.toStdString(), kind, now) == ReasonPost::Appeared)
        trace(text, kind == ReasonKind::Error ? FloatNoticeKind::Error : FloatNoticeKind::Warning, true);
    modeBar_.setReason(text, kind);
    if (kind != ReasonKind::Hint)
        markTouched();
}

void RackView::markTouched()
{
    // El control que se tocó hace un instante se marca un momento (sin animación): `lastPressed_` lo fija `mouseDown`.
    const auto now = juce::Time::getMillisecondCounter();
    auto* c = lastPressed_.getComponent();
    if (c == nullptr || now - lastPressedMs_ > 2500 || !c->isVisible() || !isParentOf(c))
        return;
    const auto box = getLocalArea(c, c->getLocalBounds());
    if (box.isEmpty() || box.getWidth() > 420 || box.getHeight() > 320)
        return; // un fondo o una columna entera no es «un control»: no se enmarca
    flash_.colour = Theme::colour(theme_.palette().mute);
    flash_.radius = theme_.cornerRadius();
    flash_.setBounds(box.expanded(2).getIntersection(getLocalBounds()));
    flash_.setVisible(true);
    flash_.toFront(false);
    flash_.repaint();
    flashUntilMs_ = static_cast<std::int64_t>(now) + ReasonLine::kFlashMs;
}

void RackView::mouseDown(const juce::MouseEvent& e)
{
    notePressed(e.originalComponent);
}

void RackView::tickReason(std::int64_t nowMs)
{
    if (flash_.isVisible() && nowMs >= flashUntilMs_)
        flash_.setVisible(false);
    if (reason_.tick(nowMs))
        modeBar_.setReason({}, ReasonKind::Error);
}

void RackView::report(CommandResult result, const juce::String& okText, bool reasonAlreadySaid)
{
    if (result == CommandResult::Ok)
    {
        if (okText.isNotEmpty())
            confirm(okText);
        return;
    }
    const auto text = describeResult(result);
    // WS-253 (b), CA-b2: UN solo motivo por toque. Sólo se omite el genérico cuando quien informa dice que ya explicó
    // ESTE resultado con su propio texto, más concreto (la Cadena con SHOW: `ChainView::resultExplained`). Ronda 5
    // (O-b2): ya no se descarta nada por haber un motivo reciente, así que un rechazo DISTINTO que llegue poco después
    // sustituye al anterior en la línea en vez de perderse.
    if (!text.empty() && !reasonAlreadySaid)
        showStatus(juce::String::fromUTF8(text.c_str()), FloatNoticeKind::Error);
    // Un comando rechazado deja el estado intacto: se vuelve a pintar desde la fuente para deshacer el cambio visual
    // que el propio widget haya hecho (toggle, fader).
    if (result != CommandResult::NoChange)
        for (std::size_t i = 0; i < columns_.size(); ++i)
            updateColumn(i);
}

// ---- WS-090: quitar un bus o un canal desde la tira del Rack
// --------------------------------------------------------------------------------------------------------------

void RackView::openChannelMenu(ChannelId channel)
{
    const auto plan = planChannelRemoval(source_.state(), channel);
    if (plan.block == RemoveBlock::NotFound)
        return;
    if (!choice_)
    {
        choice_ = std::make_unique<ChainChoicePanel>();
        choice_->setStyle(theme_, density_);
        choice_->onChoose = [this](const std::string& id) { chooseChannelMenuEntry(id); };
        choice_->onCancel = [this] { closeChannelMenu(); };
        addChildComponent(*choice_);
    }
    choiceChannel_ = channel;
    int position = 0;
    for (std::size_t i = 0; i < source_.state().channels.size(); ++i)
        if (source_.state().channels[i].id == channel)
            position = static_cast<int>(i) + 1;
    const auto title = juce::String(position) + "  " + juce::String::fromUTF8(plan.name.c_str());
    choice_->setContent(title, rootChannelMenuEntries(plan), {metricsFor(density_).margin, top_.getBottom()}); // WS-083
    choice_->setBounds(getLocalBounds());
    choice_->setVisible(true);
    choice_->toFront(false);
}

void RackView::closeChannelMenu()
{
    pendingRouteApply_ = nullptr;
    if (choice_)
        choice_->setVisible(false);
    cancelTemplatePick(); // WS-083: cerrar el panel en un paso de elegir cancela el flujo de copiar / aplicar
}

bool RackView::chooseChannelMenuEntry(const std::string& id)
{
    if (!channelMenuOpen())
        return false;
    const auto& entries = choice_->entries();
    if (std::none_of(entries.begin(), entries.end(),
                     [&id](const ChoiceEntry& e) { return !e.separator && e.id == id; }))
        return false;
    if (isTemplateMenuId(id)) // WS-083: copiar cadena y plantillas
        return chooseTemplateEntry(id);
    const auto channel = choiceChannel_;
    if (id == "route-latency-keep" || id == "route-latency-apply") // WS-166 (b): aviso de latencia de «Va a»
    {
        auto apply = std::move(pendingRouteApply_);
        pendingRouteApply_ = nullptr;
        closeChannelMenu();
        if (id == "route-latency-apply" && apply)
            apply();
        return true;
    }
    const auto plan = planChannelRemoval(source_.state(), channel);
    closeChannelMenu();
    if (id == "remove-keep")
        return true;
    if (id == "remove-channel")
    {
        if (!plan.allowed())
        {
            if (plan.block == RemoveBlock::ShowMode)
                report(CommandResult::Locked);
            else
                showReason(juce::String::fromUTF8(plan.blockReason.c_str()));
            return true;
        }
        if (plan.needsConfirm)
        {
            choiceChannel_ = channel;
            choice_->setContent(juce::String::fromUTF8(plan.confirmTitle.c_str()), removeConfirmEntries(plan),
                                {metricsFor(density_).margin, top_.getBottom()},
                                juce::String::fromUTF8(plan.confirmDetail.c_str()));
            choice_->setBounds(getLocalBounds());
            choice_->setVisible(true);
            choice_->toFront(false);
            return true;
        }
    }
    if ((id == "remove-channel" || id == "remove-confirm") && plan.allowed())
        report(source_.removeChannel(channel), juce::String::fromUTF8(plan.doneText.c_str()));
    return true;
}

// ---- WS-204: «Key desde…» del menú del slot
// ---------------------------------------------------------------------------------------------------------------

void RackView::openKeyMenu(PluginId plugin)
{
    const auto& state = source_.state();
    const auto entries = keySourceEntries(state, plugin, state.showMode);
    if (entries.empty())
        return;
    if (!keyPanel_)
    {
        keyPanel_ = std::make_unique<ChainChoicePanel>();
        keyPanel_->setStyle(theme_, density_);
        keyPanel_->onChoose = [this](const std::string& id) { chooseKeyMenuEntry(id); };
        keyPanel_->onCancel = [this] { closeKeyMenu(); };
        addChildComponent(*keyPanel_);
    }
    keyTarget_ = plugin;
    juce::String label = "?";
    for (const auto& ch : state.channels)
        for (const auto& s : ch.slots)
            if (s.id == plugin)
                label = juce::String::fromUTF8(s.label.c_str());
    keyPanel_->setContent(tr("app.rack.keyFrom", {{"label", label.toStdString()}}), keySourceChoices(entries),
                          {metricsFor(density_).margin, top_.getBottom()},
                          state.showMode ? juce::String::fromUTF8(keyShowReason().c_str()) : juce::String());
    keyPanel_->setBounds(getLocalBounds());
    keyPanel_->setVisible(true);
    keyPanel_->toFront(false);
}

void RackView::closeKeyMenu()
{
    if (keyPanel_)
        keyPanel_->setVisible(false);
}

bool RackView::chooseKeyMenuEntry(const std::string& id)
{
    if (!keyMenuOpen())
        return false;
    const auto& state = source_.state();
    const auto entries = keySourceEntries(state, keyTarget_, state.showMode);
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [&id](const KeySourceEntry& e) { return keySourceEntryId(e) == id; });
    if (it == entries.end())
        return false;
    const auto plugin = keyTarget_;
    closeKeyMenu();
    if (it->dimmed)
    {
        showReason(juce::String::fromUTF8(it->reason.c_str())); // el único aviso: por qué no se puede
        return true;
    }
    report(applyKeySource(source_, plugin, it->channel)); // sin aviso si sale bien: el cambio ya se ve en el Rack
    return true;
}

// ---- WS-205: «Va a», la ruta de salida de la tira
// ---------------------------------------------------------------------------------------------------------------

void RackView::openRouteMenu(ChannelId channel)
{
    const auto& state = source_.state();
    const auto entries = goesToEntries(state, channel, state.showMode); // WS-166 (a): salidas físicas y grupos
    const auto self = std::find_if(state.channels.begin(), state.channels.end(),
                                   [channel](const ChannelView& c) { return c.id == channel; });
    if (self == state.channels.end() || !self->active)
        return; // un canal inactivo no ofrece «Va a»
    if (entries.empty())
    {
        // Sin dispositivo no hay salidas que ofrecer: se dice por qué (la misma frase que la ficha de Canales).
        const auto text = noPortsText(state, false, false);
        showReason(text.empty() ? tr("app.rack.route.noPorts") : juce::String::fromUTF8(text.c_str()));
        return;
    }
    if (!routePanel_)
    {
        routePanel_ = std::make_unique<ChainChoicePanel>();
        routePanel_->setStyle(theme_, density_);
        routePanel_->onChoose = [this](const std::string& id) { chooseRouteMenuEntry(id); };
        routePanel_->onCancel = [this] { closeRouteMenu(); };
        addChildComponent(*routePanel_);
    }
    routeTarget_ = channel;
    juce::String label = "?";
    int position = 0;
    for (std::size_t i = 0; i < state.channels.size(); ++i)
        if (state.channels[i].id == channel)
        {
            position = static_cast<int>(i) + 1;
            label = juce::String::fromUTF8(state.channels[i].name.c_str());
        }
    std::vector<ChoiceEntry> choices;
    for (const auto& e : entries)
    {
        if (e.separatorBefore)
        {
            ChoiceEntry gap;
            gap.separator = true; // WS-166 (a): una línea entre las salidas físicas y los grupos
            choices.push_back(std::move(gap));
        }
        ChoiceEntry c;
        c.id = e.id;
        c.text = e.current ? i18n::tr("app.rack.route.current", {{"text", e.text}}) : e.text;
        c.current = e.current;
        c.dimmed = e.dimmed;
        c.enabled = !e.dimmed;
        c.reason = e.reason;
        choices.push_back(std::move(c));
    }
    routePanel_->setContent(tr("app.rack.routeTo", {{"position", position}, {"label", label.toStdString()}}),
                            std::move(choices), {metricsFor(density_).margin, top_.getBottom()},
                            state.showMode ? juce::String::fromUTF8(routeShowReason().c_str()) : juce::String());
    routePanel_->setBounds(getLocalBounds());
    routePanel_->setVisible(true);
    routePanel_->toFront(false);
}

void RackView::closeRouteMenu()
{
    if (routePanel_)
        routePanel_->setVisible(false);
}

bool RackView::chooseRouteMenuEntry(const std::string& id)
{
    if (!routeMenuOpen())
        return false;
    const auto& state = source_.state();
    const auto entries = goesToEntries(state, routeTarget_, state.showMode);
    const auto it = std::find_if(entries.begin(), entries.end(), [&id](const RouteEntry& e) { return e.id == id; });
    if (it == entries.end())
        return false;
    const auto channel = routeTarget_;
    const auto entry = *it;
    closeRouteMenu();
    if (entry.dimmed)
    {
        showReason(juce::String::fromUTF8(entry.reason.c_str())); // el único aviso: por qué no se puede
        return true;
    }
    if (entry.kind == RouteEntry::Kind::NewGroup)
    {
        beginNewGroup(channel); // WS-166 (a): pide el nombre y crea el grupo con el canal dentro, en una orden
        return true;
    }
    // WS-166 (b): si el cambio altera la latencia de un grupo de salidas, se avisa antes («la salida 1-2 pasará de 5,5
    // a 8,2 ms») con Cancelar y Cambiar.
    if (const auto latency = routeLatencyChanges(source_.state(), channel, entry, channelLatencyFrom(source_));
        !latency.empty())
    {
        const auto* view = [&]() -> const ChannelView*
        {
            for (const auto& c : source_.state().channels)
                if (c.id == channel)
                    return &c;
            return nullptr;
        }();
        if (!choice_)
        {
            choice_ = std::make_unique<ChainChoicePanel>();
            choice_->setStyle(theme_, density_);
            choice_->onChoose = [this](const std::string& chosen) { chooseChannelMenuEntry(chosen); };
            choice_->onCancel = [this] { closeChannelMenu(); };
            addChildComponent(*choice_);
        }
        choiceChannel_ = channel;
        pendingRouteApply_ = [this, channel, entry] { report(applyGoesTo(source_, channel, entry)); };
        choice_->setContent(juce::String::fromUTF8(routeLatencyWarningTitle(view != nullptr ? view->name : "").c_str()),
                            routeLatencyWarningEntries(), {metricsFor(density_).margin, top_.getBottom()},
                            juce::String::fromUTF8(routeLatencyWarningText(latency).c_str()));
        choice_->setBounds(getLocalBounds());
        choice_->setVisible(true);
        choice_->toFront(false);
        return true;
    }
    report(applyGoesTo(source_, channel, entry)); // sin aviso si sale bien: la ruta de la tira ya dice el cambio
    return true;
}

// WS-166 (a): «+ Nuevo grupo…» con el panel de texto de siempre; propone «Grupo N». Un solo `channel.addBus` con
// `outFrom`: el grupo hereda la salida del canal y el canal sale sólo por él.
void RackView::beginNewGroup(ChannelId channel)
{
    if (!entry_)
    {
        entry_ = std::make_unique<TextEntryPanel>();
        entry_->setStyle(theme_, density_);
        addChildComponent(*entry_);
    }
    TextEntryPanel::Config config;
    config.title = tr("app.rack.newGroup.title");
    config.summary = tr("app.rack.newGroup.summary");
    config.nameLabel = tr("app.rack.newGroup.name");
    config.initialName = juce::String::fromUTF8(proposedGroupName(source_.state()).c_str());
    config.confirmText = tr("app.rack.newGroup.create");
    entry_->onSubmit = [this, channel](const juce::String& name, const juce::String&) -> juce::String
    {
        const auto problem = groupNameProblem(source_.state(), name.toStdString());
        if (!problem.empty())
            return juce::String::fromUTF8(problem.c_str());
        RouteEntry created;
        created.kind = RouteEntry::Kind::NewGroup;
        const auto result = applyGoesTo(source_, channel, created, name.trim().toStdString());
        if (result != CommandResult::Ok)
            report(result);
        return {};
    };
    entry_->onCancel = {};
    entry_->setBounds(getLocalBounds());
    entry_->open(config);
    entry_->toFront(false);
}

void RackView::showMenuPreview(PluginId plugin)
{
    if (menuPreview_)
        removeChildComponent(menuPreview_.get());
    menuPreview_.reset();
    if (!plugin.isValid())
        return;
    for (auto& c : columns_)
        if (c->containsPlugin(plugin))
        {
            const int width = std::max(220, ChannelColumn::minWidth(density_) - 20);
            menuPreview_ = c->makeMenuPreview(plugin, width);
            if (!menuPreview_)
                return;
            addAndMakeVisible(*menuPreview_);
            // Justo debajo del slot, dentro de la vista (como lo coloca el menú real).
            auto pos = getLocalPoint(c.get(), c->slotBounds(plugin).getBottomLeft());
            pos.x = std::min(pos.x, getWidth() - menuPreview_->getWidth() - 4);
            pos.y = std::min(pos.y, getHeight() - menuPreview_->getHeight() - 4);
            menuPreview_->setTopLeftPosition(pos);
            menuPreview_->toFront(false);
            return;
        }
}

void RackView::handleDrop(PluginId plugin, ChannelId from, ChannelId to, int gap, bool copy)
{
    (void)from;
    if (copy)
        report(source_.copyPlugin(plugin, to, gap), tr("app.rack.toast.copied"));
    else
        report(source_.movePlugin(plugin, to, gap), tr("app.rack.toast.moved"));
}

// ---- WS-076: arrastrar y soltar
// --------------------------------------------------------------------------------------

void RackView::wireDropCallbacks(ChannelColumn& c)
{
    c.onDrop = [this](const CardZone::DropRequest& r) { applyDrop(r); };
    c.onDropRejected = [this](const std::string& reason)
    {
        showReason(juce::String::fromUTF8(reason.c_str()));
        for (std::size_t i = 0; i < columns_.size(); ++i)
            updateColumn(i);
    };
    c.onDropHint = [this](const std::string& text, bool)
    {
        if (!text.empty())
            showReason(juce::String::fromUTF8(text.c_str()), ReasonKind::Hint); // pista del gesto de soltar
    };
    c.onKeyMove = [this](PluginId id, MoveDir dir) { moveByKeyboard(id, dir); };
    c.undoText = [this] { return undoText(); };
    c.onUndo = [this] { undoLastOperation(); };
}

void RackView::dragOperationStarted(const juce::DragAndDropTarget::SourceDetails& details)
{
    PluginId plugin;
    ChannelId from;
    if (!CardZone::parseDragDescription(details.description, plugin, from))
        return;
    for (auto& c : columns_)
        c->cards().setDraggedPlugin(plugin);
}

void RackView::dragOperationEnded(const juce::DragAndDropTarget::SourceDetails&)
{
    if (plugins_)
        plugins_->endDrag(); // WS-078: la tarjeta de biblioteca vuelve a su aspecto
    for (auto& c : columns_)
    {
        c->cards().setDraggedPlugin(std::nullopt);
        c->cards().dragExit();
    }
}

bool RackView::runRackOperation(DropAction action, PluginId plugin, ChannelId to, int gap, PluginId target)
{
    const auto& before = source_.state();
    RackUndo pending;
    PluginRef ref;
    for (const auto& ch : before.channels)
        for (std::size_t i = 0; i < ch.slots.size(); ++i)
            if (ch.slots[i].id == plugin)
            {
                const auto& slot = ch.slots[i];
                pending.plugin = plugin;
                pending.before = allPluginIds(before);
                pending.label = slot.label;
                pending.index = static_cast<int>(i);
                pending.channel = action == DropAction::Copy ? to : ch.id;
                ref.format = parsePluginFormat(slot.format).value_or(PluginFormatId::Vst3);
                ref.uid = slot.uid;
                ref.name = slot.label;
                ref.vendor = slot.vendor;
            }
    if (!pending.plugin.isValid())
    {
        report(CommandResult::NotFound);
        return false;
    }
    CommandResult r = CommandResult::Invalid;
    juce::String okText;
    switch (action)
    {
    case DropAction::Move:
        pending.kind = UndoKind::Move;
        r = source_.movePlugin(plugin, to, gap);
        okText = tr("app.rack.toast.movedUndo", {{"shortcut", undoShortcutText()}});
        break;
    case DropAction::Copy:
        pending.kind = UndoKind::Copy;
        r = source_.copyPlugin(plugin, to, gap);
        okText = tr("app.rack.toast.copiedUndo", {{"shortcut", undoShortcutText()}});
        break;
    case DropAction::Replace:
        r = source_.replacePlugin(target, ref);
        okText = tr("app.rack.toast.replaced");
        break;
    case DropAction::None:
        return false;
    }
    if (r == CommandResult::Ok)
        undo_ = action == DropAction::Replace ? RackUndo{} : pending;
    report(r, okText);
    return r == CommandResult::Ok;
}

void RackView::closeDropPanel()
{
    if (dropPanel_)
        dropPanel_->setVisible(false);
}

bool RackView::runLibraryDrop(const CardZone::DropRequest& request)
{
    // WS-078: añadir o reemplazar con un plugin de la biblioteca. No entra en la pila de deshacer de WS-076 (como
    // reemplazar desde el rack): quitar el plugin añadido es «Quitar» en su menú.
    CommandResult r = CommandResult::Invalid;
    juce::String okText;
    if (request.action == DropAction::Add)
    {
        if (library_ == nullptr)
        {
            report(CommandResult::Unsupported);
            return false;
        }
        r = library_->addPlugin(request.to, request.libraryRef, request.gap);
        okText = tr("app.rack.toast.pluginAdded");
    }
    else if (request.action == DropAction::Replace)
    {
        r = source_.replacePlugin(request.targetPlugin, request.libraryRef);
        okText = tr("app.rack.toast.replaced");
    }
    if (r == CommandResult::Ok && prefs_)
        prefs_->markUsed(keyOf(request.libraryRef));
    report(r, okText);
    return r == CommandResult::Ok;
}

void RackView::applyDrop(const CardZone::DropRequest& request)
{
    if (request.fromLibrary && request.action == DropAction::Add)
    {
        runLibraryDrop(request);
        return;
    }
    if (request.action == DropAction::Replace || request.askKind)
    {
        if (!dropPanel_)
        {
            dropPanel_ = std::make_unique<ChainChoicePanel>();
            dropPanel_->setStyle(theme_, density_);
            dropPanel_->onChoose = [this](const std::string& id) { chooseDropEntry(id); };
            dropPanel_->onCancel = [this] { closeDropPanel(); };
            addChildComponent(*dropPanel_);
        }
        pendingDrop_ = request;
        std::vector<ChoiceEntry> entries;
        juce::String title, message;
        if (request.action == DropAction::Replace)
        {
            title = tr("app.rack.drag.replace");
            message = juce::String::fromUTF8(request.confirmText.c_str());
            entries.push_back({"replace", i18n::tr("app.rack.drop.replaceButton"), true, false, false});
        }
        else
        {
            title = tr("app.rack.drop.title");
            entries.push_back({"move", i18n::tr("app.rack.drag.moveHere"), true, false, false});
            entries.push_back({"copy", i18n::tr("app.rack.drag.copyHere"), true, false, false});
        }
        dropPanel_->setContent(title, entries, {metricsFor(density_).margin, top_.getBottom()}, message);
        dropPanel_->setBounds(getLocalBounds());
        dropPanel_->setVisible(true);
        dropPanel_->toFront(false);
        return;
    }
    runRackOperation(request.action, request.plugin, request.to, request.gap, request.targetPlugin);
}

bool RackView::chooseDropEntry(const std::string& id)
{
    if (!dropPanelOpen())
        return false;
    const auto r = pendingDrop_;
    closeDropPanel();
    if (id == "replace" && r.fromLibrary)
        return runLibraryDrop(r);
    if (id == "replace")
        return runRackOperation(DropAction::Replace, r.plugin, r.to, r.gap, r.targetPlugin);
    if (id == "move")
        return runRackOperation(DropAction::Move, r.plugin, r.to, r.gap, r.targetPlugin);
    if (id == "copy")
        return runRackOperation(DropAction::Copy, r.plugin, r.to, r.gap, r.targetPlugin);
    return false;
}

bool RackView::moveByKeyboard(PluginId plugin, MoveDir dir)
{
    const auto plan = planKeyboardMove(source_.state(), plugin, dir);
    if (!plan.valid)
    {
        showReason(juce::String::fromUTF8(plan.reason.c_str()));
        return false;
    }
    const bool ok = runRackOperation(DropAction::Move, plugin, plan.to, plan.gap, {});
    if (ok)
        for (auto& c : columns_)
            if (auto* card = c->cards().cardFor(plugin))
                card->grabKeyboardFocus();
    return ok;
}

bool RackView::undoLastOperation()
{
    const auto plan = planUndo(source_.state(), undo_);
    if (!plan.possible)
    {
        showReason(juce::String::fromUTF8(plan.reason.c_str()));
        if (!undo_.empty() && !source_.state().showMode)
            undo_ = {}; // el rack cambió: la entrada ya no vale
        return false;
    }
    CommandResult r = CommandResult::Ok;
    if (plan.kind == UndoKind::CopyChain) // WS-083: quita todos los plugins que trajo la copia / la plantilla
    {
        for (const auto id : plan.plugins)
        {
            r = source_.removePlugin(id);
            if (r != CommandResult::Ok && r != CommandResult::NoChange)
                break;
        }
    }
    else
        r = plan.kind == UndoKind::Move ? source_.movePlugin(plan.plugin, plan.channel, plan.gap)
                                        : source_.removePlugin(plan.plugin);
    if (r == CommandResult::Ok || r == CommandResult::NoChange)
    {
        undo_ = {};
        report(CommandResult::Ok, tr("app.rack.toast.undone"));
        return true;
    }
    report(r);
    return false;
}

bool RackView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && help_.mode()) // WS-154: Esc sale del modo ayuda (primero)
    {
        help_.setMode(false);
        return true;
    }
    if (key == juce::KeyPress::escapeKey && cutsPanel_.isOpen()) // WS-153 (c): y después cierra el panel de cortes
    {
        cutsPanel_.close();
        return true;
    }
    if (key == juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0))
    {
        undoLastOperation();
        return true;
    }
    return false;
}

void RackView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    top_.setPanic(source_.state().panic, steadyNowMs()); // WS-050 (b): "activo · N s" avanza aunque no haya cambios
    if (now - lastCutsTickMs_ >= 500) // WS-153 (c): a los 60 s el contador de cortes pierde el relleno
    {
        lastCutsTickMs_ = now;
        top_.tickCuts();
    }
    if (flow_.step != FlowStep::Idle)
        pumpFlow(); // WS-083: plazos de la copia / aplicación en curso
    if (animate_)
    {
        source_.update(static_cast<double>(now - startMs_) / 1000.0);
        updatePeakHolds(); // WS-225 (b): la retención cuenta aunque la vista general no esté abierta
        expireHighlight(steadyNowMs());
        for (auto& c : columns_)
            c->setMeters(source_.meters(c->channelId()));
        output_.setLevels(source_.outputMeters(), static_cast<std::int64_t>(now));
        if (bankBarShown_ && viewport_.isVisible())
            updateBankActivity(); // WS-225 (a): el punto de cada banco, con los niveles que ya llegan
        top_.setCpuPercent(source_.cpuPercent());
        if (screen_ && screen_->isVisible())
            screen_->updateMeters(); // WS-209 (b): sólo con la pantalla de plugin a la vista (repinta sólo medidores)
    }
    if (mapping_ && mapping_->isVisible())
        mapping_->tick(now); // WS-114 (d): seguimiento del aprendizaje y medidores del selector de canal
    if (channels_ && channels_->isVisible())
        channels_->tick(now); // WS-114 (c): medidores de la lista de canales
    if (ownership_ != nullptr)
        ownership_->poll(); // WS-123: latido y comprobación de dueños (barato)
    if (now - lastFloatPollMs_ >= 250)
    {
        // WS-113: ventanas flotantes. Minimizar la app las oculta y restaurarla las muestra (el estado de la ventana,
        // no `isShowing()`: Ajustes y otras vistas ocultan el Rack sin minimizar nada).
        lastFloatPollMs_ = now;
        if (auto* peer = getPeer())
            floats_.windowMinimised(peer->isMinimised());
        if (floats_.count() > 0)
            floats_.refresh();
    }
    tickReason(static_cast<std::int64_t>(now)); // WS-253 (a): la línea de motivo se borra sola y el realce se apaga
}

namespace
{
/// Nodo del lienzo por su nombre: in, pre, trim, out, plN, ndN, chN.in.
NodeId parseChainNode(const juce::String& token, ChannelId own)
{
    if (token == "in")
        return makeNodeId(NodeSpace::ChannelInput, own.value);
    if (token == "pre")
        return makeNodeId(NodeSpace::ChannelPre, own.value);
    if (token == "trim")
        return makeNodeId(NodeSpace::ChannelTrim, own.value);
    if (token == "out")
        return makeNodeId(NodeSpace::ChannelOutput, own.value);
    if (token.startsWith("pl"))
        return makeNodeId(NodeSpace::Plugin, static_cast<std::uint32_t>(token.substring(2).getIntValue()));
    if (token.startsWith("nd"))
        return makeNodeId(NodeSpace::Host, static_cast<std::uint32_t>(token.substring(2).getIntValue()));
    if (token.startsWith("ch") && token.endsWith(".in"))
        return makeNodeId(NodeSpace::ChannelInput,
                          static_cast<std::uint32_t>(token.substring(2, token.length() - 3).getIntValue()));
    return NodeId{};
}
} // namespace

std::string RackView::runChainAction(const juce::StringArray& parts)
{
    showChain(true);
    if (!chain_)
        return "sin vista";
    auto& cv = *chain_;
    const auto sub = parts[1];
    const auto node = [&](int i) { return parts.size() > i ? parseChainNode(parts[i], cv.channel()) : NodeId{}; };
    if (sub == "select")
        cv.selectNode(node(2));
    else if (sub == "menu")
        cv.openMenu(node(2));
    else if (sub == "pick")
    {
        juce::StringArray rest;
        for (int i = 2; i < parts.size(); ++i)
            rest.add(parts[i]);
        if (!cv.chooseEntry(rest.joinIntoString(":").toStdString()))
            return "sin panel o entrada";
    }
    else if (sub == "out")
        cv.tapOutPort(node(2));
    else if (sub == "in")
        cv.tapInPort(node(2), parts.size() > 3 && parts[3] == "sc" ? InputPort::Sidechain : InputPort::Main);
    else if (sub == "edge" && parts.size() >= 3)
        cv.selectEdge(parts[2].getIntValue());
    else if (sub == "cancel")
        cv.cancelConnect();
    else if (sub == "removeedge")
        cv.removeSelectedEdge();
    else if (sub == "tolinear")
        cv.returnToLinear();
    else if (sub == "remove")
        cv.requestRemoveChannel();
    else if (sub == "confirm" && parts.size() >= 3)
        cv.chooseEntry(parts[2] == "yes" ? "remove-confirm" : "remove-keep");
    else if (sub == "addplugin")
        cv.addPluginNode();
    else if (sub == "zoom" && parts.size() >= 3)
        cv.setZoomLevel(parts[2].getIntValue());
    else if (sub == "step" && parts.size() >= 3)
        cv.stepChannel(parts[2].getIntValue());
    else if (sub == "scroll" && parts.size() >= 4)
        cv.scrollTo(parts[2].getIntValue(), parts[3].getIntValue());
    else if (sub == "close")
        cv.closeOverlay();
    else if (sub == "clear")
        cv.clearSelection();
    else
        return "accion desconocida";
    return "ok";
}

std::string RackView::runPluginScreenAction(const juce::StringArray& parts)
{
    const auto sub = parts[1];
    if (const auto id = parsePluginId(sub.toStdString()))
    {
        showPluginScreen(true, *id);
        return pluginScreenVisible() ? "ok" : "plugin inexistente";
    }
    if (!pluginScreenVisible() || !screen_)
        return "sin pantalla de plugin";
    auto& ps = *screen_;
    const auto index = [&](int i) { return parts.size() > i ? parts[i].getIntValue() - 1 : -1; };
    auto* control = ps.paramList().control(index(2));
    if (sub == "next")
        return ps.goNext() ? "ok" : "extremo";
    if (sub == "prev")
        return ps.goPrevious() ? "ok" : "extremo";
    if (sub == "bypass")
        ps.toggleBypass();
    else if (sub == "editor")
        ps.openEditor(true);
    else if (sub == "params" || sub == "generic") // WS-113: la hoja «Parámetros» (antes «UI genérica»)
    {
        if (ps.paramsSheetOpen())
            ps.closeParamsSheet();
        else
            ps.openParamsSheet();
    }
    else if (sub == "float" || sub == "pin") // WS-113: «Flotante» (antes «Fijar»)
        ps.floatEditor(true);
    else if (sub == "dock")
        ps.dockFloating();
    else if (sub == "add")
        ps.requestAddAfter();
    else if (sub == "closeall")
        closeAllFloatingWindows();
    else if (sub == "tab" && parts.size() >= 3)
    {
        const auto* tab = ps.tabsBar().tab(parts[2].getIntValue() - 1);
        if (tab == nullptr)
            return "pestana inexistente";
        const auto& tabs = ps.tabsBar().model().tabs;
        ps.switchToPlugin(tabs[static_cast<std::size_t>(parts[2].getIntValue() - 1)].plugin);
    }
    else if (sub == "channel" && parts.size() >= 3)
    {
        const auto& channels = ps.tabsBar().model().channels;
        const auto i = parts[2].getIntValue() - 1;
        if (i < 0 || i >= static_cast<int>(channels.size()))
            return "canal inexistente";
        return ps.switchToChannel(channels[static_cast<std::size_t>(i)].id) ? "ok" : "canal vacio";
    }
    else if (sub == "close")
        ps.close();
    else if (sub == "scroll" && parts.size() >= 3)
        ps.scrollTo(parts[2].getIntValue());
    else if (control == nullptr)
        return "parametro inexistente";
    else if (sub == "set" && parts.size() >= 4)
    {
        control->beginGesture();
        control->dragTo(parts[3].getFloatValue());
        control->endGesture();
    }
    else if (sub == "default")
        control->resetToDefault();
    else if (sub == "text" && parts.size() >= 4)
        return control->commitText(parts[3]) ? "ok" : "texto no valido";
    else if (sub == "edit")
        control->beginTextEdit();
    else
        return "accion desconocida";
    return "ok";
}

std::string RackView::runMappingAction(const juce::String& sub, const juce::String& arg)
{
    if (!mapping_ || !mapping_->isVisible())
        return "el modo Mapping no está a la vista";
    auto& mv = *mapping_;
    const auto findRow = [&](const juce::String& id) -> const MappingRow*
    {
        for (const auto& row : mv.allRows())
            if (row.id == id.toStdString())
                return &row;
        return nullptr;
    };
    if (sub == "filter")
        mv.setFilterText(arg);
    else if (sub == "source")
    {
        std::optional<MapSource> src;
        for (int i = 0; i < kMapSourceCount; ++i)
            if (arg.equalsIgnoreCase(juce::String(mapSourceChip(static_cast<MapSource>(i)))))
                src = static_cast<MapSource>(i);
        if (!src && !arg.equalsIgnoreCase("all") && !arg.equalsIgnoreCase("note") && !arg.equalsIgnoreCase("nota"))
            return "fuente desconocida";
        if (arg.equalsIgnoreCase("note") || arg.equalsIgnoreCase("nota"))
            src = MapSource::Note;
        mv.setSourceFilter(src);
    }
    else if (sub == "channel")
    {
        if (arg.equalsIgnoreCase("all"))
            mv.setChannelFilter(std::nullopt);
        else if (const auto id = parseChannelId(arg.toStdString()))
            mv.setChannelFilter(*id);
        else
            return "canal desconocido";
    }
    else if (sub == "unassigned")
        mv.setShowUnassigned(arg.getIntValue() != 0);
    else if (sub == "learn" || sub == "remove" || sub == "key")
    {
        const auto* row = findRow(arg);
        if (row == nullptr)
            return "fila desconocida";
        const MappingRow copy = *row;
        if (sub == "learn")
            mv.learn(copy);
        else if (sub == "remove")
            mv.remove(copy);
        else
            mv.beginKeyCapture(copy);
    }
    else if (sub == "chord")
    {
        const auto chord = parseKeyChord(arg.toStdString());
        if (!chord)
            return "tecla ilegible";
        if (!mv.handleCaptureKey(*chord))
            return "no se está capturando";
    }
    else if (sub == "reassign")
        mv.confirmKeyReassign();
    else if (sub == "tick")
    {
        // Avanza el motor simulado sin depender del reloj real: pasos de 100 ms sobre el tiempo de la UI.
        const double elapsed = static_cast<double>(juce::Time::getMillisecondCounter() - startMs_) / 1000.0;
        tickClock_ = std::max(tickClock_, elapsed);
        for (int n = arg.getIntValue(); n > 0; --n)
        {
            tickClock_ += 0.1;
            source_.update(tickClock_);
        }
        mv.refresh();
    }
    else
        return "acción de Mapping desconocida";
    return "ok";
}

std::string RackView::runChannelsAction(const juce::String& sub, const juce::String& arg)
{
    if (!channels_ || !channels_->isVisible())
        return "el modo Canales no está a la vista";
    auto& cv = *channels_;
    if (sub == "tab")
    {
        if (arg.equalsIgnoreCase("device") || arg.equalsIgnoreCase("dispositivo"))
            cv.setTab(ChannelsTab::Device);
        else if (arg.equalsIgnoreCase("channels") || arg.equalsIgnoreCase("canales"))
            cv.setTab(ChannelsTab::Channels);
        else
            return "subpestaña desconocida";
        syncScreens();
        return "ok";
    }
    if (sub == "tick")
    {
        // Avanza el motor simulado sin depender del reloj real: pasos de 100 ms sobre el tiempo de la UI.
        const double elapsed = static_cast<double>(juce::Time::getMillisecondCounter() - startMs_) / 1000.0;
        tickClock_ = std::max(tickClock_, elapsed);
        for (int n = arg.getIntValue(); n > 0; --n)
        {
            tickClock_ += 0.1;
            source_.update(tickClock_);
        }
        cv.refresh();
        cv.tick(juce::Time::getMillisecondCounter());
        return "ok";
    }
    if (cv.tab() != ChannelsTab::Channels)
        return "la subpestaña Canales no está a la vista";
    if (sub == "select")
    {
        const auto id = parseChannelId(arg.toStdString());
        if (!id)
            return "canal desconocido";
        cv.selectChannel(*id);
    }
    else if (sub == "rename")
        return cv.rename(arg.toStdString()) ? "ok" : "sin cambios";
    else if (sub == "renameopen")
        cv.openRename();
    else if (sub == "entry") // escribe en el campo abierto y pulsa Aceptar; devuelve el motivo si lo rechaza
    {
        if (!cv.entryOpen())
            return "no hay ningún campo abierto";
        cv.entryPanel().setName(arg);
        if (cv.entryPanel().submit())
            return "ok";
        return cv.entryPanel().error().toStdString();
    }
    else if (sub == "entrycancel")
        cv.entryPanel().cancel();
    else if (sub == "colour")
    {
        if (arg.startsWith("#") || arg.length() >= 3) // «#E0A030» o «E0A030»; con 1 o 2 cifras es una muestra (1 a 12)
        {
            const auto parsed = parseColourText(arg.toStdString());
            if (!parsed)
                return "color desconocido";
            cv.setColour(*parsed);
        }
        else
        {
            const int index = arg.getIntValue() - 1; // 1 a 12: la muestra de la paleta
            if (index < 0 || index >= 12)
                return "muestra desconocida";
            cv.swatch(index).activate();
        }
    }
    else if (sub == "customopen")
        cv.openCustomColour();
    else if (sub == "trim")
    {
        if (arg == "reset")
            cv.resetTrim();
        else
            cv.stepTrim(arg.getIntValue());
    }
    else if (sub == "mute")
        cv.toggleMute();
    else if (sub == "solo")
        cv.toggleSolo();
    else if (sub == "in" || sub == "out")
        cv.togglePort(sub == "in", arg.getIntValue());
    else if (sub == "move")
        cv.move(arg.getIntValue());
    else if (sub == "add")
        cv.addChannel(false);
    else if (sub == "addbus")
        cv.addChannel(true);
    else if (sub == "remove")
        cv.requestRemove();
    else if (sub == "confirm")
        return cv.confirmRemove(arg.equalsIgnoreCase("yes") || arg.equalsIgnoreCase("si")) ? "ok" : "sin cambios";
    else if (sub == "chain")
        cv.openChainButton().onClick();
    else if (sub == "scroll")
        cv.scrollCardTo(arg.getIntValue());
    else
        return "acción de Canales desconocida";
    return "ok";
}

std::string RackView::runAction(const juce::String& action)
{
    const auto parts = juce::StringArray::fromTokens(action, ":", "");
    const auto kind = parts[0];
    const auto pl = [&](int i) { return parsePluginId(parts[i].toStdString()); };
    const auto ch = [&](int i) { return parseChannelId(parts[i].toStdString()); };
    const auto& st = source_.state();

    if (kind == "channels") // WS-114 (c): como mapping, el argumento puede llevar «:» (un nombre, un color)
    {
        const auto rest = action.fromFirstOccurrenceOf("channels:", false, false);
        return runChannelsAction(rest.upToFirstOccurrenceOf(":", false, false),
                                 rest.fromFirstOccurrenceOf(":", false, false));
    }
    if (kind == "mapping") // WS-114 (d): el id de una fila lleva «:» (sn2:pc), así que se parte a mano
    {
        const auto rest = action.fromFirstOccurrenceOf("mapping:", false, false);
        return runMappingAction(rest.upToFirstOccurrenceOf(":", false, false),
                                rest.fromFirstOccurrenceOf(":", false, false));
    }

    CommandResult r = CommandResult::Invalid;
    if (kind == "bypass" && parts.size() >= 2 && pl(1))
    {
        bool current = false;
        for (const auto& c : st.channels)
            for (const auto& s : c.slots)
                if (s.id == *pl(1))
                    current = s.bypass;
        r = source_.setBypass(*pl(1), !current);
    }
    else if (kind == "chainbypass" && parts.size() >= 2 && ch(1))
    {
        bool allByp = false;
        for (const auto& c : st.channels)
            if (c.id == *ch(1))
                allByp = !c.slots.empty() &&
                         std::all_of(c.slots.begin(), c.slots.end(), [](const SlotView& s) { return s.bypass; });
        r = source_.setChainBypass(*ch(1), !allByp);
    }
    else if ((kind == "mute" || kind == "solo") && parts.size() >= 2 && ch(1))
    {
        bool current = false;
        for (const auto& c : st.channels)
            if (c.id == *ch(1))
                current = kind == "mute" ? c.mute : c.solo;
        r = kind == "mute" ? source_.setMute(*ch(1), !current) : source_.setSolo(*ch(1), !current);
    }
    else if (kind == "trim" && parts.size() >= 3 && ch(1))
        r = source_.setTrimDb(*ch(1), parts[2].getFloatValue());
    else if ((kind == "move" || kind == "copy") && parts.size() >= 4 && pl(1) && ch(2))
        r = kind == "move" ? source_.movePlugin(*pl(1), *ch(2), parts[3].getIntValue())
                           : source_.copyPlugin(*pl(1), *ch(2), parts[3].getIntValue());
    else if (kind == "remove" && parts.size() >= 2 && pl(1))
        r = source_.removePlugin(*pl(1));
    else if (kind == "snap" && parts.size() >= 2)
        r = source_.stepSnapshot(parts[1].getIntValue());
    else if (kind == "show" && parts.size() >= 2)
        r = source_.setShowMode(parts[1].getIntValue() != 0);
    else if (kind == "showoff" && parts.size() >= 2)
    {
        // Mismo camino que el toque en el interruptor, con el tiempo del reloj de la UI (sin entrada del SO).
        auto& sw = top_.showSwitch();
        const auto t = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
        sw.pressAt(t);
        sw.releaseAt(t + 40);
        return sw.isLatched() ? (sw.isArmed() ? "armado" : "sin cambios") : "ok";
    }
    else if (kind == "mode" && parts.size() >= 2) // WS-114 (b): como una pulsación en la franja o una tecla
    {
        const auto mode = modeFromKey(parts[1].toStdString());
        if (!mode)
            return "modo desconocido";
        if (*mode == Mode::Chain && parts.size() >= 3 && ch(2) && nav_.mode != Mode::Chain)
        {
            showView(MainView::Chain);
            showChain(true, *ch(2));
            return "ok";
        }
        showMode(*mode);
        return "ok";
    }
    else if (kind == "layer" && parts.size() >= 2 && parts[1] == "close")
        return closeLayer() ? "ok" : "sin capa";
    else if (kind == "view" && parts.size() >= 2)
    {
        if (parts[1] == "settings") // WS-061: abre Ajustes por el mismo camino que el botón de la barra inferior
        {
            if (!onSettingsRequested)
                return "sin Ajustes: esta vista no la monta";
            onSettingsRequested();
            return "ok";
        }
        if (parts[1] == "io")
            showIo(true); // WS-114 (c): Canales › Dispositivo
        else if (parts[1] == "channels")
            showView(MainView::Channels);
        else if (parts[1] == "chain")
            showChain(true, parts.size() >= 3 && ch(2) ? *ch(2) : ChannelId{});
        else if (parts[1] == "plugins")
        {
            std::optional<PluginLibraryView::PickTarget> target;
            if (parts.size() >= 3 && ch(2))
            {
                int gap = 0;
                for (const auto& c : st.channels)
                    if (c.id == *ch(2))
                        gap = static_cast<int>(c.slots.size());
                if (parts.size() >= 4)
                    gap = parts[3].getIntValue();
                target = PluginLibraryView::PickTarget{*ch(2), gap};
            }
            showPlugins(true, target);
        }
        else
        {
            showChannels(false);
            showChain(false);
            showPlugins(false);
            showMapping(false); // WS-227: un view:* desconocido (p. ej. live) vuelve al Rack desde cualquier modo
            showSnapshots(parts[1] == "snapshots");
        }
        return "ok";
    }
    else if (kind == "plus" && parts.size() >= 2 && ch(1))
    {
        requestAddPlugin(*ch(1));
        return "ok";
    }
    else if (kind == "card" && parts.size() >= 2 && pl(1)) // WS-075: un toque en la tarjeta del plugin
    {
        for (auto& c : columns_)
            if (c->containsPlugin(*pl(1)))
            {
                c->cards().activateCard(*pl(1));
                const auto open = c->cards().openPlugin();
                return open && *open == *pl(1) ? "abierto" : (pluginScreenVisible() ? "pantalla" : "plegado");
            }
        return "plugin no encontrado";
    }
    else if (kind == "panel" && parts.size() >= 2) // WS-075: panel:open (primera tarjeta de cada tira) | panel:close
    {
        int opened = 0;
        for (auto& c : columns_)
        {
            if (parts[1] == "close")
                c->cards().closePanel();
            else if (parts[1] == "open" && !c->cards().slots().empty())
            {
                // setOpenPlugin pliega solo si el panel no cabe (activateCard abriría la pantalla de plugin).
                c->cards().setOpenPlugin(c->cards().slots().front().id);
                opened += c->cards().panel() != nullptr ? 1 : 0;
            }
        }
        return parts[1] == "open" ? std::to_string(opened) + " paneles abiertos" : "ok";
    }
    else if (kind == "pin" && parts.size() >= 2 && pl(1)) // WS-075: fijar o soltar en la tira
    {
        for (auto& c : columns_)
            if (c->containsPlugin(*pl(1)))
            {
                bool pinned = false;
                for (const auto& slot : c->cards().slots())
                    if (slot.id == *pl(1))
                        pinned = slot.pinned;
                return c->cards().setPinned(*pl(1), !pinned) ? (pinned ? "suelto" : "fijado") : "sin cambios";
            }
        return "plugin no encontrado";
    }
    else if (kind == "output") // WS-075: un toque en la sección de salida
    {
        output_.activate();
        return ioVisible() ? "ok" : "bloqueado";
    }
    else if (kind == "plugin" && parts.size() >= 2)
        return runPluginScreenAction(parts);
    else if (kind == "replace" && parts.size() >= 2 && pl(1))
    {
        requestReplacePlugin(*pl(1));
        return "ok";
    }
    else if (kind == "plugins" && parts.size() >= 2)
        return runPluginsAction(parts);
    else if (kind == "chain" && parts.size() >= 2)
        return runChainAction(parts);
    else if (kind == "io" && parts.size() >= 2)
    {
        showIo(true);
        auto& iv = channels_->ensureDevice();
        const auto sub = parts[1];
        if (sub == "backend" && parts.size() >= 3)
            iv.selectBackend(parts[2].toStdString());
        else if (sub == "pick" && parts.size() >= 3)
        {
            for (int i = 0; i < iv.deviceRowCount(); ++i)
                if (iv.deviceRow(i)->getTitle().containsIgnoreCase(parts[2]))
                {
                    iv.chooseDevice(i);
                    break;
                }
        }
        else if (sub == "pickin" && parts.size() >= 3) // WS-034 (b): tipos con entradas y salidas separadas
        {
            for (int i = 0; i < iv.inputRowCount(); ++i)
                if (iv.inputRow(i)->getTitle().containsIgnoreCase(parts[2]))
                {
                    iv.chooseInput(i);
                    break;
                }
        }
        else if (sub == "pickout" && parts.size() >= 3)
        {
            for (int i = 0; i < iv.outputRowCount(); ++i)
                if (iv.outputRow(i)->getTitle().containsIgnoreCase(parts[2]))
                {
                    iv.chooseOutput(i);
                    break;
                }
        }
        else if (sub == "detail")
            iv.requestDetail();
        else if (sub == "rate" && parts.size() >= 3)
            iv.chooseSampleRate(parts[2].getDoubleValue());
        else if (sub == "buffer" && parts.size() >= 3)
            iv.chooseBufferSize(parts[2].getIntValue());
        else if (sub == "in" && parts.size() >= 4)
            iv.tapInput(parts[2].getIntValue() - 1, parts[3].getIntValue());
        else if (sub == "out" && parts.size() >= 4)
            iv.tapOutput(parts[2].getIntValue() - 1, parts[3].getIntValue());
        else if (sub == "loopback")
            iv.startLoopback();
        else if (sub == "resetxruns")
            iv.resetXruns();
        else if (sub == "rescan")
            iv.rescan();
        else if (sub == "scroll" && parts.size() >= 3)
            iv.scrollLeftTo(parts[2].getIntValue());
        else
            return "accion desconocida";
        return "ok";
    }
    else if (kind == "snapshot" && parts.size() >= 2)
    {
        showSnapshots(true);
        auto& sv = *snapshots_;
        const auto sub = parts[1];
        const auto before = source_.state().snapshots.size();
        if (sub == "save")
            sv.saveNew();
        else if (sub == "update")
            sv.updateSelected();
        else if (sub == "select" && parts.size() >= 3)
            sv.select(parts[2].getIntValue() - 1);
        else if (sub == "recall" && parts.size() >= 3)
        {
            sv.select(parts[2].getIntValue() - 1);
            sv.recallIndex(parts[2].getIntValue() - 1);
        }
        else if (sub == "renameopen")
            sv.beginRename();
        else if (sub == "rename" && parts.size() >= 3)
            sv.commitRename(parts[2]);
        else if (sub == "colour" && parts.size() >= 3)
            sv.setColourIndex(parts[2].getIntValue() - 1);
        else if (sub == "pc" && parts.size() >= 4)
        {
            sv.setPendingChannel(parts[2].getIntValue());
            sv.setPendingProgram(parts[3].getIntValue());
            sv.assignTrigger();
        }
        else if (sub == "pcclear")
            sv.clearTrigger();
        else if (sub == "nocolour")
            sv.clearColour(); // WS-103
        else if (sub == "keyopen")
            sv.beginKeyCapture(); // WS-103: entra en captura; la tecla se "pulsa" con `key`
        else if (sub == "key" && parts.size() >= 3)
        {
            // WS-103: construye la pulsación en código (nunca entrada del sistema): snapshot:key:ctrl+F5
            const auto chord = parseKeyChord(parts[2].toStdString());
            if (!chord)
                return "tecla desconocida";
            sv.handleCaptureKey(*chord);
        }
        else if (sub == "keyclear")
            sv.clearKey();
        else if (sub == "keyyes")
            sv.confirmKeyReassign();
        else if (sub == "keyno")
            sv.cancelKeyReassign();
        else if (sub == "delete")
            sv.deleteSelected();
        else if (sub == "deletehold")
        {
            auto& b = sv.deleteButton();
            const auto t = static_cast<std::int64_t>(juce::Time::getMillisecondCounter());
            b.pressAt(t);
            b.tickAt(t + ConfirmGesture::holdMs);
            b.releaseAt(t + ConfirmGesture::holdMs + 20);
        }
        else
            return "accion desconocida";
        return before == source_.state().snapshots.size()
                   ? "ok"
                   : "ok (" + std::to_string(source_.state().snapshots.size()) + " snapshots)";
    }
    else if (const auto templateResult = runTemplateAction(parts); templateResult.has_value())
        return *templateResult; // WS-083
    else if (kind == "chmenu" && parts.size() >= 2 && ch(1))
    {
        openChannelMenu(*ch(1));
        return channelMenuOpen() ? "ok" : "sin menu";
    }
    else if (kind == "chpick" && parts.size() >= 2)
        // WS-083: los ids de los pasos llevan ":" (copy-to:ch2)
        return chooseChannelMenuEntry(parts.joinIntoString(":", 1).toStdString()) ? "ok" : "entrada desconocida";
    else if (kind == "addch")
        r = source_.addChannel(parts.size() >= 2 ? parts[1].toStdString() : i18n::tr("app.default.newChannel"));
    else if (kind == "device" && parts.size() >= 2)
        r = source_.changeDevice(parts[1].toStdString());
    else if (kind == "menu" && parts.size() >= 2)
    {
        if (parts[1] == "off")
            showMenuPreview(PluginId{});
        else if (pl(1))
            showMenuPreview(*pl(1));
        return "ok";
    }

    const auto text = describeResult(r);
    if (r != CommandResult::Ok && r != CommandResult::NoChange)
        showStatus(juce::String::fromUTF8(text.c_str()), FloatNoticeKind::Error); // WS-091: un rechazo es un error
    return r == CommandResult::Ok ? "ok" : (text.empty() ? "sin cambios" : text);
}
} // namespace backlinedsp::ui
