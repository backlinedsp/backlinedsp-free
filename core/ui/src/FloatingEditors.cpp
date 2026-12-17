#include "backlinedsp/ui/FloatingEditors.h"

#include "backlinedsp/ui/Tr.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr juce::uint32 kNeverOpenedGraceMs = 5000; ///< sin llegar a verse Visible en este tiempo, se da por fallida
constexpr juce::uint32 kSaveDelayMs = 1000;
constexpr juce::uint32 kRestoreGraceMs = 3000; ///< WS-128: margen para la respuesta de un `editor.show` tras una capa
constexpr juce::uint32 kAvoidRetryMs =
    1500; ///< WS-179 (b): sin respuesta del motor, la misma recolocación se reintenta pasado este tiempo
constexpr int kAvoidMargin = 12; ///< WS-179 (b): holgura entre la flotante y la zona protegida
constexpr juce::uint32 kAvoidSettleMs =
    200; ///< WS-179 (b): la caja solapada debe verse igual este tiempo antes de moverla
constexpr int kAvoidMaxTries = 3;
constexpr juce::uint32 kHideGraceMs = 3000; ///< WS-179 (b): plazo para ver `Hidden` tras un `editor.hide`
constexpr juce::uint32 kHideRetryMs = 5000; ///< WS-179 (b): entre dos `editor.hide` de la misma ventana
constexpr int kHideMaxAttempts = 3; ///< WS-179 (b): `editor.hide` por episodio ///< WS-179 (b): órdenes de recolocación
                                    ///< por episodio antes de rendirse

juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

/// WS-115: la ventana flotante pide el tamaño natural (`fit: "none"`, acotado a la pantalla por el motor).
void applyFloatingFit(EditorPlacement& placement)
{
    placement.fit = EditorFit::None;
}

/// WS-155: `editor.close` aceptado = la ventana ya no está (Ok), ya no estaba (NoChange) o el plugin ya no existe
/// (NotFound). Cualquier otra respuesta es un rechazo: la ventana sigue viva.
bool closeAccepted(CommandResult r) noexcept
{
    return r == CommandResult::Ok || r == CommandResult::NoChange || r == CommandResult::NotFound;
}
} // namespace

FloatingEditors::FloatingEditors(IRackSource& source) : source_(source)
{
}

// WS-123: avisos de EditorOwnership (reabrir con dueño las ventanas que no lo recuperaron).
class FloatingEditors::OwnerListener final : public EditorOwnership::Listener
{
public:
    explicit OwnerListener(FloatingEditors& owner) : owner_(owner)
    {
    }
    bool reopenOwned(PluginId plugin) override
    {
        return owner_.reopenOwned(plugin);
    }

private:
    FloatingEditors& owner_;
};

FloatingEditors::~FloatingEditors()
{
    if (ownership_ != nullptr && ownerListener_ != nullptr)
        ownership_->removeListener(ownerListener_.get());
}

void FloatingEditors::setOwnership(EditorOwnership* ownership)
{
    if (ownership_ != nullptr && ownerListener_ != nullptr)
        ownership_->removeListener(ownerListener_.get());
    ownership_ = ownership;
    if (ownership_ != nullptr)
    {
        if (ownerListener_ == nullptr)
            ownerListener_ = std::make_unique<OwnerListener>(*this);
        ownership_->addListener(ownerListener_.get());
    }
}

EditorFocus FloatingEditors::ownedFocus(bool bringToFront) const
{
    EditorFocus focus;
    focus.bringToFront = bringToFront;
    if (ownership_ != nullptr)
        focus.ownerWindow = ownership_->ownerWindowForCommand();
    return focus;
}

bool FloatingEditors::reopenOwned(PluginId plugin)
{
    // Sólo una flotante visible: una oculta recibe el dueño en su próximo `editor.show`.
    if (!set_.contains(plugin) || source_.pluginDetail(plugin).editor != EditorStatus::Visible)
        return false;
    remember(plugin); // la posición se conserva al volver a abrirla
    // Antes de cerrar: un `refresh` entre el cierre y la nueva apertura no debe tomarla por cerrada por el usuario
    if (auto* entry = entryOf(plugin))
    {
        entry->seenVisible = false;
        entry->openedMs = juce::Time::getMillisecondCounter();
    }
    source_.closeEditor(plugin);
    const auto r = source_.openEditor(plugin, placementFor(plugin), ownedFocus());
    if (onResult)
        onResult(r);
    return true;
}

FloatingEditors::Entry* FloatingEditors::entryOf(PluginId plugin)
{
    for (auto& e : entries_)
        if (e.plugin == plugin)
            return &e;
    return nullptr;
}

std::vector<FloatRect> FloatingEditors::areas() const
{
    if (!areasOverride_.empty())
        return areasOverride_;
    std::vector<FloatRect> out;
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* primary = displays.getPrimaryDisplay();
    const auto add = [&](const juce::Displays::Display& d)
    {
        const auto r = d.userBounds.toNearestInt();
        out.push_back({r.getX(), r.getY(), r.getWidth(), r.getHeight()});
    };
    if (primary != nullptr)
        add(*primary);
    for (const auto& d : displays.displays)
        if (&d != primary)
            add(d);
    return out;
}

int FloatingEditors::displayFor(const FloatRect& where) const
{
    if (displayOverride_ >= 0)
        return displayOverride_;
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    if (displays.displays.isEmpty())
        return 0;
    const auto* d = displays.getDisplayForPoint(juce::Point<int>(where.x + 40, where.y + 40).toFloat());
    if (d == nullptr)
        d = displays.getPrimaryDisplay();
    return d == nullptr ? 0 : std::max(0, static_cast<int>(d - displays.displays.begin()));
}

IRect FloatingEditors::areaContaining(const IRect& box) const
{
    const auto all = areas();
    const FloatRect* best = nullptr;
    long long bestArea = -1;
    // Sin tamaño, el punto de partida decide la pantalla
    const IRect probe = box.empty() ? IRect{box.x, box.y, 1, 1} : box;
    for (const auto& a : all)
    {
        const IRect r{a.x, a.y, a.width, a.height};
        long long o = 0;
        if (rectsOverlap(r, probe))
            o = static_cast<long long>(std::min(r.right(), probe.right()) - std::max(r.x, probe.x)) *
                (std::min(r.bottom(), probe.bottom()) - std::max(r.y, probe.y));
        if (o > bestArea)
        {
            bestArea = o;
            best = &a;
        }
    }
    return best == nullptr ? IRect{} : IRect{best->x, best->y, best->width, best->height};
}

void FloatingEditors::setProtectedZones(std::vector<juce::Rectangle<int>> zones)
{
    protectedZones_ = std::move(zones);
}

juce::uint32 FloatingEditors::nowMs() const
{
    return clock_ ? clock_() : juce::Time::getMillisecondCounter();
}

std::vector<IRect> FloatingEditors::zoneRects() const
{
    std::vector<IRect> zones;
    for (const auto& z : currentZones())
        if (!z.isEmpty())
            zones.push_back({z.getX(), z.getY(), z.getWidth(), z.getHeight()});
    return zones;
}

int FloatingEditors::engineHiddenCount(PluginId except) const
{
    // Lo que el motor tendrá oculto: lo que ya publica `Hidden` (de cualquier origen), más las órdenes de ocultar que
    // acabamos de enviar y aún no se ven publicadas (dentro de una misma pasada pueden ser varias) y las ocultas por
    // una capa o por minimizar.
    std::set<std::uint32_t> hidden;
    for (const auto& channel : source_.state().channels)
        for (const auto& slot : channel.slots)
            if (slot.id != except && source_.pluginDetail(slot.id).editor == EditorStatus::Hidden)
                hidden.insert(slot.id.value);
    for (const auto& [id, mark] : hideMark_)
        if (id != except.value && !mark.recovering)
            hidden.insert(id);
    for (const auto& [id, box] : hiddenByCover_)
        if (id != except.value)
            hidden.insert(id);
    for (const auto id : hiddenByMinimise_)
        if (id != except.value)
            hidden.insert(id);
    return static_cast<int>(hidden.size());
}

// El estado visible sale del HECHO (la caja que publica el motor), no de si el remedio funcionó.
void FloatingEditors::syncPanicState()
{
    bool any = false;
    const auto zones = zoneRects();
    const auto now = nowMs();
    const auto ids = set_.ids(); // copia: puede cerrarse alguna
    for (const auto id : ids)
    {
        const auto detail = source_.pluginDetail(id);
        if (const auto it = hideMark_.find(id.value); it != hideMark_.end())
        {
            auto& mark = it->second;
            if (detail.editor == EditorStatus::Hidden)
            {
                if (!mark.recovering)
                {
                    if (!set_.panicHidden(id)) // el motor confirmó `Hidden`: ahora sí es «oculta»
                    {
                        set_.setPanicHidden(id, true);
                        any = true;
                        if (onStatus)
                            onStatus(
                                tr("app.plugin.floating.status.panicHidden", {{"name", labelOf(id).toStdString()}}),
                                NoticeClass::Event);
                    }
                }
                else if (now - mark.ms >= kRestoreGraceMs)
                {
                    // La recuperación no se vio: no se cierra en silencio, se avisa y el ojo dice la verdad (sigue
                    // oculta)
                    mark.recovering = false;
                    mark.ms = now;
                    set_.setPanicHidden(id, true);
                    any = true;
                    if (onStatus)
                        onStatus(tr("app.plugin.floating.status.notShown", {{"name", labelOf(id).toStdString()}}),
                                 NoticeClass::Event);
                }
            }
            else if (detail.editor == EditorStatus::Visible)
            {
                if (mark.recovering || now - mark.ms >= kHideGraceMs)
                {
                    // Recuperada, o el motor aceptó ocultarla y sigue a la vista (el solape lo dice más abajo)
                    hideMark_.erase(it);
                    if (set_.panicHidden(id))
                    {
                        set_.setPanicHidden(id, false);
                        any = true;
                    }
                }
            }
            else if (detail.editor == EditorStatus::Closed)
            {
                // El motor sólo conserva `kMaxHiddenEditors` ventanas ocultas y cierra la más antigua al pasar de ahí
                hideMark_.erase(id.value);
                set_.close(id); // también limpia sus marcas
                entries_.erase(
                    std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.plugin == id; }),
                    entries_.end());
                hideTrack_.erase(id.value);
                avoided_.erase(id.value);
                seen_.erase(id.value);
                any = true;
                if (onStatus)
                    onStatus(tr("app.plugin.floating.status.engineClosed", {{"name", labelOf(id).toStdString()}}),
                             NoticeClass::Event);
                continue;
            }
        }
        const bool over =
            detail.editor == EditorStatus::Visible && detail.placement.width > 0 && detail.placement.height > 0 &&
            detail.placement.frame != "none" && !minimised_ &&
            !overlapState({{id.value,
                            {detail.placement.x, detail.placement.y, detail.placement.width, detail.placement.height}}},
                          zones)
                 .empty();
        if (over != set_.panicOver(id))
        {
            set_.setPanicOver(id, over);
            any = true;
        }
    }
    if (any)
        changed();
}

bool FloatingEditors::tryHide(PluginId plugin, const IRect& box, bool manual)
{
    auto& track = hideTrack_[plugin.value];
    const auto now = nowMs();
    if (!manual && (track.attempts >= kHideMaxAttempts || (track.attempts > 0 && now - track.lastMs < kHideRetryMs)))
        return false; // acotado: nunca una orden por sondeo
    if (engineHiddenCount(plugin) >= kMaxHiddenEditors)
        return false; // la tercera oculta haría que el motor CERRARA otra: se queda a la vista con el aviso
    ++track.attempts;
    track.lastMs = now;
    remember(plugin); // la posición se conserva
    // Se marca ANTES de ordenar: la respuesta del motor puede llegar dentro de la propia llamada y `refresh` no debe
    // tomar la ventana oculta por una que el usuario cerró.
    hideMark_[plugin.value] = {box, now, false};
    const auto r = source_.hideEditor(plugin); // editor.hide: una orden, sin primer plano
    if (onResult)
        onResult(r);
    if (r != CommandResult::Ok && r != CommandResult::NoChange)
    {
        hideMark_.erase(plugin.value); // rechazada: el solape sigue avisando; no se reintenta antes de `kHideRetryMs`
        return false;
    }
    return true;
}

void FloatingEditors::enforceProtected()
{
    if (minimised_)
        return;
    const auto zones = zoneRects();
    if (zones.empty())
        return;
    const auto now = nowMs();
    for (const auto id : set_.ids())
    {
        if (hiddenByCover_.count(id.value) != 0 || hiddenByMinimise_.count(id.value) != 0 ||
            restoring_.count(id.value) != 0 || hideMark_.count(id.value) != 0)
            continue; // oculta por nosotros: se comprueba al volver
        const auto detail = source_.pluginDetail(id);
        if (detail.editor == EditorStatus::Visible &&
            (detail.placement.width <= 0 || detail.placement.height <= 0 || detail.placement.frame == "none"))
        {
            // Caja no publicada o no fiable: no se puede derivar el solape (límite documentado). Y no se arrastra una
            // lectura antigua: cuando vuelva a publicarla se empieza de cero (asentado incluido)
            seen_.erase(id.value);
            continue;
        }
        if (detail.editor != EditorStatus::Visible)
            continue;
        const IRect box{detail.placement.x, detail.placement.y, detail.placement.width, detail.placement.height};
        bool overlapping = false;
        for (const auto& z : zones)
            overlapping = overlapping || rectsOverlap(box, z);
        if (!overlapping)
        {
            avoidWarned_.erase(id.value); // quedó libre: el próximo episodio vuelve a avisar
            avoided_.erase(id.value);
            seen_.erase(id.value);
            hideTrack_.erase(id.value);
            continue;
        }
        // Mientras el usuario arrastra, la caja cambia en cada muestra: no se mueve bajo su mano. Sólo se actúa cuando
        // la misma caja solapada se ve estable un rato (el sondeo es de 250 ms: a la segunda lectura ya vale).
        if (const auto s = seen_.find(id.value); s == seen_.end() || !(s->second.box == box))
        {
            seen_[id.value] = {box, now};
            continue;
        }
        if (now - seen_[id.value].firstMs < kAvoidSettleMs)
            continue;
        auto& record = avoided_[id.value]; // crea el registro si no existía (tries = 0)
        if (record.tries > 0 && record.from == box && now - record.ms < kAvoidRetryMs)
            continue; // el motor aún no ha respondido a la orden anterior
        const auto plan = planFloatAvoid(box, zones, areaContaining(box), kAvoidMargin);
        // Primero se intenta apartarla (hasta 3 veces); sin sitio libre o agotados los intentos, se intenta ocultarla
        // (con tope y espaciado). Si nada de eso se puede, la ventana sigue a la vista y el aviso fijo sale del solape.
        if (!plan.resolved || (plan.moved && record.tries >= kAvoidMaxTries))
        {
            tryHide(id, box, false);
            continue;
        }
        record.from = box;
        record.ms = now;
        if (plan.moved)
        {
            ++record.tries;
            EditorPlacement placement;
            placement.x = plan.bounds.x;
            placement.y = plan.bounds.y;
            placement.width = box.w; // mismo tamaño: sólo se mueve
            placement.height = box.h;
            placement.display = displayFor({plan.bounds.x, plan.bounds.y, box.w, box.h});
            placement.fullscreen = false;
            placement.frame = EditorFrame::Native;
            applyFloatingFit(placement);
            ++avoidMoves_;
            const auto r = source_.showEditorAt(id, placement, ownedFocus()); // sin primer plano: no se pidió
            if (onResult)
                onResult(r);
        }
        if (avoidWarned_.insert(id.value).second && onStatus)
            onStatus(tr("app.plugin.floating.status.moved"), NoticeClass::Event);
    }
}

juce::String FloatingEditors::labelOf(PluginId plugin) const
{
    for (const auto& channel : source_.state().channels)
        for (const auto& slot : channel.slots)
            if (slot.id == plugin)
                return fromStd(slot.label);
    return tr("app.plugin.floating.labelFallback");
}

FloatingEditors::PanicHiddenText FloatingEditors::panicHiddenTexts() const
{
    const auto& over = set_.panicOverIds();
    const auto& hidden = set_.panicHiddenIds();
    const auto total = over.size() + hidden.size();
    if (total == 0)
        return {};
    if (total == 1)
    {
        // Una sola ventana: forma completa y forma breve («Ventana de «X» …» y ««X» …»), cada una con su clave; la
        // interfaz elige la breve cuando el aviso no cabe (WS-305: ya no se recorta texto traducido).
        const bool isOver = !over.empty();
        const auto name = labelOf(isOver ? over.front() : hidden.front()).toStdString();
        return {tr(isOver ? "app.plugin.floating.panic.over.one" : "app.plugin.floating.panic.hidden.one",
                   {{"name", name}}),
                tr(isOver ? "app.plugin.floating.panic.over.brief" : "app.plugin.floating.panic.hidden.brief",
                   {{"name", name}})};
    }
    // Varias: se distingue cuántas están sobre los controles y cuántas ocultas («2 ventanas sobre PÁNICO · 1 oculta»)
    const int nOver = static_cast<int>(over.size());
    const int nHidden = static_cast<int>(hidden.size());
    if (nOver == 0)
    {
        const auto text = tr("app.plugin.floating.panic.hiddenMany", {{"count", nHidden}});
        return {text, text};
    }
    auto text = tr("app.plugin.floating.panic.overPart", {{"count", nOver}});
    if (nHidden > 0)
        text = tr("app.plugin.floating.panic.both",
                  {{"over", text.toStdString()},
                   {"hidden", tr("app.plugin.floating.panic.hiddenPart", {{"count", nHidden}}).toStdString()}});
    return {text, text};
}

juce::String FloatingEditors::panicHiddenText() const
{
    return panicHiddenTexts().full;
}

bool FloatingEditors::recoverPanicHidden(PluginId plugin)
{
    const auto zones = zoneRects();
    if (const auto stored = hideMark_.find(plugin.value); stored != hideMark_.end() || set_.panicHidden(plugin))
    {
        // Oculta: se busca un sitio libre y se muestra ahí
        const IRect box = stored != hideMark_.end() ? stored->second.box : IRect{};
        const auto plan = planFloatAvoid(box, zones, areaContaining(box), kAvoidMargin);
        if (!plan.resolved)
        {
            if (onStatus)
                onStatus(tr("app.plugin.floating.status.noRoom", {{"name", labelOf(plugin).toStdString()}}),
                         NoticeClass::CommandError);
            return false;
        }
        EditorPlacement placement;
        placement.x = plan.bounds.x;
        placement.y = plan.bounds.y;
        placement.width = box.w;
        placement.height = box.h;
        placement.display = displayFor({plan.bounds.x, plan.bounds.y, box.w, box.h});
        placement.fullscreen = false;
        placement.frame = EditorFrame::Native;
        applyFloatingFit(placement);
        restoring_[plugin.value] = juce::Time::getMillisecondCounter(); // margen para la respuesta del motor
        // Se marca ANTES de ordenar: la respuesta puede llegar dentro de la propia llamada
        const auto previous = hideMark_.count(plugin.value) != 0 ? hideMark_[plugin.value] : HideMark{};
        hideMark_[plugin.value] = {box, nowMs(), true};
        const auto r = source_.showEditorAt(plugin, placement, ownedFocus()); // sin primer plano: no se pidió
        if (onResult)
            onResult(r);
        if (r != CommandResult::Ok && r != CommandResult::NoChange)
        {
            restoring_.erase(plugin.value);
            if (const auto m = hideMark_.find(plugin.value); m != hideMark_.end())
                m->second = previous; // sigue oculta, como estaba
            if (onStatus)
                onStatus(tr("app.plugin.floating.status.couldNotShow", {{"name", labelOf(plugin).toStdString()}}),
                         NoticeClass::CommandError);
            return false;
        }
        // La marca sigue hasta ver `Visible`; si el motor no la muestra, `syncPanicState` lo dice a los 3 s y el ojo
        // sigue rojo
        avoided_.erase(plugin.value);
        seen_.erase(plugin.value);
        hideTrack_.erase(plugin.value);
        changed();
        return true;
    }
    if (!set_.panicOver(plugin))
        return false;
    // A la vista sobre los controles: se aparta ahora; sin sitio, se oculta (si el motor tiene hueco para otra oculta)
    const auto detail = source_.pluginDetail(plugin);
    const IRect box{detail.placement.x, detail.placement.y, detail.placement.width, detail.placement.height};
    const auto plan = planFloatAvoid(box, zones, areaContaining(box), kAvoidMargin);
    if (plan.resolved && plan.moved)
    {
        EditorPlacement placement;
        placement.x = plan.bounds.x;
        placement.y = plan.bounds.y;
        placement.width = box.w;
        placement.height = box.h;
        placement.display = displayFor({plan.bounds.x, plan.bounds.y, box.w, box.h});
        placement.fullscreen = false;
        placement.frame = EditorFrame::Native;
        applyFloatingFit(placement);
        ++avoidMoves_;
        const auto r = source_.showEditorAt(plugin, placement, ownedFocus());
        if (onResult)
            onResult(r);
        return r == CommandResult::Ok || r == CommandResult::NoChange;
    }
    if (!plan.resolved && tryHide(plugin, box, true))
        return true;
    if (onStatus)
        onStatus(tr("app.plugin.floating.status.cannotHide", {{"name", labelOf(plugin).toStdString()}}),
                 NoticeClass::Event);
    return false;
}

std::optional<SavedWindow> FloatingEditors::savedPosition(PluginId plugin) const
{
    if (prefs_ == nullptr)
        return std::nullopt;
    const auto key = floatingKey(source_.state(), plugin);
    if (!key)
        return std::nullopt;
    return prefs_->floatPosition(*key);
}

void FloatingEditors::changed()
{
    if (onChanged)
        onChanged();
}

EditorPlacement FloatingEditors::placementFor(PluginId plugin) const
{
    std::optional<FloatRect> saved;
    if (const auto s = savedPosition(plugin))
        saved = FloatRect{s->x, s->y, s->width, s->height};
    auto where = planFloatingWindow(saved, 0, 0, areas(), static_cast<int>(set_.size()));
    // WS-179 (b): ni siquiera la posición recordada puede quedar sobre PÁNICO, SHOW o los cues. Con tamaño recordado se
    // comprueba la ventana entera; sin él (se abre a su tamaño natural) se evita todo lo que quedaría debajo o a la
    // derecha del punto de partida.
    const auto zonesNow = currentZones();
    if (!zonesNow.empty())
    {
        std::vector<IRect> zones;
        for (const auto& z : zonesNow)
            if (!z.isEmpty())
                zones.push_back({z.getX(), z.getY(), z.getWidth(), z.getHeight()});
        const IRect box{where.x, where.y, saved ? saved->width : 0, saved ? saved->height : 0};
        const auto plan = planFloatAvoid(box, zones, areaContaining(box), kAvoidMargin);
        where.x = plan.bounds.x;
        where.y = plan.bounds.y;
    }
    EditorPlacement placement;
    placement.x = where.x;
    placement.y = where.y;
    placement.width = 0; // tamaño natural del editor: sólo se coloca
    placement.height = 0;
    placement.display = displayFor(where);
    placement.fullscreen = false;
    placement.frame = EditorFrame::Native;
    applyFloatingFit(placement); // WS-115: fit none (tamaño natural, acotado a la pantalla por el motor)
    return placement;
}

FloatingEditors::OpenResult FloatingEditors::open(PluginId plugin, bool fromTouch)
{
    const auto detail = source_.pluginDetail(plugin);
    if (!detail.known)
        return OpenResult::NotFound;
    if (!detail.hasEditor)
    {
        if (onStatus)
            onStatus(tr("app.plugin.floating.status.noEditor"), NoticeClass::CommandError);
        return OpenResult::NoEditor;
    }
    const auto focus = ownedFocus(fromTouch && foregroundRequests_); // WS-123: `ownerWindow` con la conexión local
    if (set_.contains(plugin))
    {
        if (set_.panicHidden(plugin) || set_.panicOver(plugin) || hideMark_.count(plugin.value) != 0) // WS-179 (b)
            return recoverPanicHidden(plugin) ? OpenResult::Brought : OpenResult::Rejected;
        const auto r = source_.showEditor(plugin, focus);
        if (onResult)
            onResult(r);
        return OpenResult::Brought;
    }
    if (set_.full())
    {
        if (onStatus)
            onStatus(fromStd(floatingLimitText(set_.limit())), NoticeClass::CommandError);
        return OpenResult::Limit;
    }
    // La ventana del hueco no tiene marco: el marco se decide al crearla, así que se cierra y se abre con el nativo
    // (recrearla sobre la marcha robaría el primer plano, WS-012).
    if (detail.editor != EditorStatus::Closed && detail.placement.frame != "native")
        source_.closeEditor(plugin);
    else if (detail.editor == EditorStatus::Visible && ownership_ != nullptr && ownership_->enabled() &&
             !ownership_->released() && !ownership_->ownsEditor(detail.placement))
        source_.closeEditor(
            plugin); // WS-123: el dueño sólo se fija al crear: visible y sin la app como dueña, se recrea

    const auto placement = placementFor(plugin);
    set_.open(plugin);
    Entry entry;
    entry.plugin = plugin;
    entry.openedMs = juce::Time::getMillisecondCounter();
    entries_.push_back(entry);
    const auto r = source_.openEditor(plugin, placement, focus);
    if (onResult)
        onResult(r);
    if (r != CommandResult::Ok && r != CommandResult::NoChange)
    {
        set_.close(plugin);
        entries_.pop_back();
        return OpenResult::Rejected;
    }
    changed();
    return OpenResult::Opened;
}

void FloatingEditors::remember(PluginId plugin)
{
    if (prefs_ == nullptr || minimised_)
        return;
    const auto detail = source_.pluginDetail(plugin);
    if (!detail.known || detail.editor != EditorStatus::Visible || detail.placement.width <= 0 ||
        detail.placement.height <= 0 || detail.placement.frame == "none")
        return;
    const auto key = floatingKey(source_.state(), plugin);
    if (!key)
        return;
    const SavedWindow window{detail.placement.x, detail.placement.y, detail.placement.width, detail.placement.height};
    if (prefs_->setFloatPosition(*key, window))
    {
        dirty_ = true;
        lastChangeMs_ = juce::Time::getMillisecondCounter();
    }
}

bool FloatingEditors::close(PluginId plugin)
{
    if (!set_.contains(plugin))
        return false;
    remember(plugin);
    const auto r = source_.closeEditor(plugin);
    if (onResult)
        onResult(r);
    if (!closeAccepted(r))
    {
        // WS-155: el motor rechazó `editor.close`: la ventana sigue viva y sigue contando como abierta (el ojo y
        // «Flotante» no mienten). Se avisa; no cambia nada más.
        if (onStatus)
            onStatus(tr("app.plugin.floating.status.closeFailed"), NoticeClass::CommandError);
        return false;
    }
    set_.close(plugin);
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.plugin == plugin; }),
                   entries_.end());
    hiddenByMinimise_.erase(plugin.value);
    hiddenByCover_.erase(plugin.value);
    restoring_.erase(plugin.value);
    avoided_.erase(plugin.value);
    seen_.erase(plugin.value);
    hideMark_.erase(plugin.value);
    hideTrack_.erase(plugin.value);
    avoidWarned_.erase(plugin.value);
    refresh(true);
    changed();
    return true;
}

FloatingEditors::ToggleResult FloatingEditors::toggle(PluginId plugin, bool fromTouch)
{
    if (set_.panicHidden(plugin) || set_.panicOver(plugin) || hideMark_.count(plugin.value) != 0)
        return recoverPanicHidden(plugin) ? ToggleResult::Opened : ToggleResult::Refused;
    if (set_.contains(plugin))
        return close(plugin) ? ToggleResult::Closed : ToggleResult::Refused;
    const auto r = open(plugin, fromTouch);
    return r == OpenResult::Opened || r == OpenResult::Brought ? ToggleResult::Opened : ToggleResult::Refused;
}

int FloatingEditors::closeAll()
{
    const auto ids = set_.ids();
    for (const auto id : ids)
        remember(id);
    int n = 0;
    int refused = 0;
    for (const auto id : ids)
    {
        const auto r = source_.closeEditor(id);
        if (onResult)
            onResult(r);
        if (!closeAccepted(r))
        {
            ++refused; // WS-155: sigue contando como abierta
            continue;
        }
        set_.close(id);
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.plugin == id; }),
                       entries_.end());
        hiddenByMinimise_.erase(id.value);
        hiddenByCover_.erase(id.value);
        restoring_.erase(id.value);
        avoided_.erase(id.value);
        seen_.erase(id.value);
        hideMark_.erase(id.value);
        hideTrack_.erase(id.value);
        avoidWarned_.erase(id.value);
        ++n;
    }
    if (refused > 0 && onStatus)
        onStatus(tr("app.plugin.floating.status.closeRefused", {{"count", refused}}), NoticeClass::CommandError);
    refresh(true);
    if (n > 0)
        changed();
    return n;
}

void FloatingEditors::refresh(bool force)
{
    bool any = false;
    const auto now = juce::Time::getMillisecondCounter();
    // Otra sesión: los ids de instancia pueden repetirse con otros plugins; el motor ya cerró sus ventanas
    if (const auto& session = source_.state().sessionId; session != sessionId_)
    {
        if (!sessionId_.empty() && set_.size() > 0)
        {
            set_.closeAll();
            entries_.clear();
            hiddenByMinimise_.clear();
            hiddenByCover_.clear();
            hideMark_.clear();
            hideTrack_.clear();
            any = true;
        }
        sessionId_ = session;
    }
    // Plugins que ya no existen
    for (const auto gone : set_.prune(source_.state()))
    {
        entries_.erase(
            std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.plugin == gone; }),
            entries_.end());
        hiddenByMinimise_.erase(gone.value);
        hiddenByCover_.erase(gone.value);
        hideMark_.erase(gone.value);
        hideTrack_.erase(gone.value);
        any = true;
    }
    // Ventanas que el usuario cerró con el botón de su marco
    const auto ids = set_.ids();
    for (const auto id : ids)
    {
        auto* entry = entryOf(id);
        if (entry == nullptr)
            continue;
        const auto detail = source_.pluginDetail(id);
        if (detail.editor == EditorStatus::Visible)
        {
            entry->seenVisible = true;
            restoring_.erase(id.value);
            remember(id);
            continue;
        }
        if (const auto it = restoring_.find(id.value); it != restoring_.end())
        {
            if (now - it->second < kRestoreGraceMs)
                continue; // el `editor.show` de la capa aún no ha vuelto: no es una ventana cerrada por el usuario
            restoring_.erase(it);
        }
        if (minimised_ || hiddenByMinimise_.count(id.value) != 0 || hiddenByCover_.count(id.value) != 0 ||
            hideMark_.count(id.value) != 0)
            continue; // oculta por nosotros, no por el usuario
        const bool neverShown = !entry->seenVisible && now - entry->openedMs > kNeverOpenedGraceMs;
        if (entry->seenVisible || neverShown)
        {
            // Una ventana con marco que el usuario ocultó con su botón se cierra del todo: el hueco necesita una sin
            // marco y la ventana vieja no cambiaría de marco (y liberar su memoria). WS-113.
            if (detail.editor == EditorStatus::Hidden)
                source_.closeEditor(id);
            set_.close(id);
            entries_.erase(
                std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.plugin == id; }),
                entries_.end());
            any = true;
        }
    }
    syncPanicState();   // WS-179 (b): el estado visible sale del hecho (la caja publicada), no del remedio
    enforceProtected(); // WS-179 (b): remedios acotados: apartar, ocultar
    if (dirty_ && (force || now - lastChangeMs_ >= kSaveDelayMs) && prefs_ != nullptr)
    {
        prefs_->save();
        dirty_ = false;
    }
    if (any)
        changed();
}

void FloatingEditors::windowMinimised(bool minimised)
{
    if (minimised == minimised_)
        return;
    if (minimised)
    {
        // Antes de ocultar nada: la respuesta del motor puede llegar dentro de la propia llamada y `refresh` no debe
        // tomar la ventana oculta por una que el usuario cerró.
        std::vector<PluginId> toHide;
        std::vector<PluginId> visible;
        for (const auto id : set_.ids())
        {
            const auto detail = source_.pluginDetail(id);
            if (detail.editor != EditorStatus::Visible)
                continue;
            visible.push_back(id);
            // WS-123: con la dueña publicada el SO oculta la ventana con la app (sin cambiar su visibilidad): ni
            // `editor.hide` ahora ni `editor.show` al restaurar
            if (ownership_ == nullptr || !ownership_->coupledFor(detail.placement))
                toHide.push_back(id);
        }
        for (const auto id : visible)
            remember(id);
        minimised_ = true;
        for (const auto id : toHide)
            hiddenByMinimise_.insert(id.value);
        for (const auto id : toHide)
            source_.hideEditor(id);
        return;
    }
    minimised_ = false;
    for (const auto raw : hiddenByMinimise_)
        if (set_.contains(PluginId{raw}))
        {
            const auto r = source_.showEditor(PluginId{raw}, ownedFocus()); // sin primer plano: no se pidió
            if (onResult)
                onResult(r);
        }
    hiddenByMinimise_.clear();
}

void FloatingEditors::setCover(const std::optional<juce::Rectangle<int>>& layer)
{
    std::optional<IRect> area;
    if (layer.has_value())
        area = IRect{layer->getX(), layer->getY(), layer->getWidth(), layer->getHeight()};
    std::vector<FloatWindow> visible, hidden;
    for (const auto id : set_.ids())
    {
        if (const auto it = hiddenByCover_.find(id.value); it != hiddenByCover_.end())
        {
            hidden.push_back({id.value, it->second});
            continue;
        }
        const auto detail = source_.pluginDetail(id);
        if (detail.editor == EditorStatus::Visible && detail.placement.width > 0 && detail.placement.height > 0)
            visible.push_back(
                {id.value, {detail.placement.x, detail.placement.y, detail.placement.width, detail.placement.height}});
    }
    const auto plan = planFloatCover(area, visible, hidden);
    for (const auto raw : plan.hide)
    {
        if (minimised_)
            continue; // ya está oculta con la app
        for (const auto& v : visible)
            if (v.id == raw)
                hiddenByCover_[raw] = v.bounds;
        remember(PluginId{raw});
        source_.hideEditor(PluginId{raw}); // editor.hide, nunca editor.close: conserva la memoria del editor
    }
    for (const auto raw : plan.show)
    {
        hiddenByCover_.erase(raw);
        if (!set_.contains(PluginId{raw}))
            continue;
        if (minimised_)
        {
            hiddenByMinimise_.insert(raw); // vuelve al restaurar la app
            continue;
        }
        restoring_[raw] = juce::Time::getMillisecondCounter();
        const auto r = source_.showEditor(PluginId{raw}, ownedFocus()); // sin primer plano: no se pidió
        if (onResult)
            onResult(r);
    }
}
} // namespace backlinedsp::ui
