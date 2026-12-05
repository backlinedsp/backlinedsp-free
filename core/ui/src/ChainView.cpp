#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChainOutputColumn.h"
#include "backlinedsp/ui/ConsoleStyle.h"

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/FontRegistry.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/Icons.h"
#include "backlinedsp/ui/LayoutMetrics.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/PluginLibraryState.h"
#include "backlinedsp/ui/rack/StripLogic.h"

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

juce::String fromStd(const std::string& s)
{
    return juce::String::fromUTF8(s.c_str());
}

constexpr float kDimmed = 0.45f;

juce::Rectangle<float> toFloat(const IRect& r)
{
    return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
}

juce::Point<float> toPoint(IPoint p)
{
    return {static_cast<float>(p.x), static_cast<float>(p.y)};
}

/// Los botones de un panel pueden estar ejecutando su propio onClick cuando el panel se reconstruye: se retiran de la
/// jerarquía y se destruyen en el siguiente turno del bucle de mensajes.
void retireButtons(std::vector<std::unique_ptr<WsButton>>& buttons)
{
    if (buttons.empty())
        return;
    auto holder = std::make_shared<std::vector<std::unique_ptr<WsButton>>>(std::move(buttons));
    buttons.clear();
    juce::MessageManager::callAsync([holder]() mutable { holder->clear(); });
}

/// Radio de las esquinas del tema (2 px en los Clásicos, el de la densidad en los demás).
float themedRadius(const Theme& theme, Density density)
{
    return static_cast<float>(layoutForTheme(theme.mode(), density, currentTextScale()).radiusCard);
}

juce::String zoomLabel(double zoom)
{
    return juce::String::fromUTF8(formatPercentText(zoom).c_str()); // WS-140
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// ChainCanvas
// ---------------------------------------------------------------------------------------------------------------------
ChainCanvas::ChainCanvas()
{
    setTitle(utf8("Lienzo de la cadena"));
    help::set(*this, "chain.canvas");
    hold_.fn = [this] { holdFired_ = triggerLongPress(holdHit_); };
}

juce::Rectangle<int> ChainCanvas::emptyHintRect() const
{
    if (emptyHint_.isEmpty())
        return {};
    const auto m = metricsFor(density());
    // Ancho visible del lienzo (la vista lo fija: el lienzo puede ser más ancho que su ventana de desplazamiento)
    const int avail = hintAreaWidth_ > 0 ? hintAreaWidth_ : getWidth();
    const int w = std::max(std::min(avail - 2 * m.margin, 60 * m.fontHeight), 1);
    juce::AttributedString text;
    text.setJustification(juce::Justification::centred);
    text.append(emptyHint_, theme().uiFont(density()), theme().textSecondary());
    juce::TextLayout layout;
    layout.createLayout(text, static_cast<float>(w));
    const int h = static_cast<int>(std::ceil(layout.getHeight()));
    const int x = m.margin + std::max((avail - 2 * m.margin - w) / 2, 0);
    const int y = std::min(geometry_.height + m.margin, std::max(getHeight() - h - m.margin, 0));
    return {x, y, w, h};
}

void ChainCanvas::setEmptyHintWidth(int width)
{
    if (width == hintAreaWidth_)
        return;
    hintAreaWidth_ = width;
    repaint();
}

void ChainCanvas::setEmptyHint(const juce::String& text)
{
    if (text == emptyHint_)
        return;
    emptyHint_ = text;
    repaint();
}

bool ChainCanvas::triggerLongPress(const Hit& hit)
{
    return hit.kind != HitKind::None && onLongPress && onLongPress(hit);
}

void ChainCanvas::styleChanged()
{
    recompute();
    repaint();
}

void ChainCanvas::recompute()
{
    geometry_ = computeChainGeometry(state_, density(), zoom_, tallModules_, gainLine_);
    radius_ = layoutForTheme(theme().mode(), density(), currentTextScale()).radiusCard;
    computed_ = true;
    rebuildCables();
    syncEyes();
}

// ---- WS-155: el ojo de cada nodo Plugin. Es un IconButton hijo del lienzo (táctil >= ctl, foco, accesibilidad y ayuda
// como cualquier botón); su sitio sale de `nodeEyeRect` y su estado de `eyeStatusFor` + las ventanas abiertas.
void ChainCanvas::setFloating(const FloatingSet* floating)
{
    floating_ = floating;
    syncEyes();
}

IconButton* ChainCanvas::eyeFor(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return nullptr;
    const auto it = eyes_.find(n->plugin.value);
    return it != eyes_.end() && it->second->isVisible() ? it->second.get() : nullptr;
}

EyeStatus ChainCanvas::eyeStatusOf(NodeId node) const
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return EyeStatus::Hidden;
    const auto it = eyeStatus_.find(n->plugin.value);
    return it != eyeStatus_.end() ? it->second : EyeStatus::Hidden;
}

IconButton* ChainCanvas::bypassFor(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return nullptr;
    const auto it = bypass_.find(n->plugin.value);
    return it != bypass_.end() && it->second->isVisible() ? it->second.get() : nullptr;
}

ModuleKeyCell* ChainCanvas::keyCellFor(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return nullptr;
    const auto it = keys_.find(n->plugin.value);
    return it != keys_.end() && it->second->isVisible() ? it->second.get() : nullptr;
}

ModulePatchCell* ChainCanvas::patchCellFor(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Input || !patch_ || !patch_->isVisible())
        return nullptr;
    return patch_.get();
}

namespace
{
/// Alto del rótulo del ⊕: el hueco entre filas (`rowGap`) menos 2 px.
int joinLabelHeight(Density density, double zoom)
{
    return std::max(static_cast<int>(std::lround(static_cast<double>(controlHeight(density)) / 2.0 * zoom)) - 2, 12);
}
} // namespace

IRect ChainCanvas::joinLabelOf(NodeId node) const
{
    const auto* box = geometry_.find(node);
    if (box == nullptr)
        return {};
    return joinLabelRect(state_, *box, joinLabelHeight(density(), zoom_), zoom_ < 1.0);
}

void ChainCanvas::setTapMarkers(std::vector<TapMarkerSpec> markers)
{
    if (markers == tapMarkers_)
        return;
    tapMarkers_ = std::move(markers);
    repaint();
}

IRect ChainCanvas::tapMarkerRectOf(NodeId node) const
{
    if (zoom_ < 1.0 ||
        std::none_of(tapMarkers_.begin(), tapMarkers_.end(), [node](const TapMarkerSpec& m) { return m.node == node; }))
        return {};
    const auto* box = geometry_.find(node);
    if (box == nullptr)
        return {};
    // Bajo el nodo, en el hueco entre filas; un ⊕ (un aro) se ensancha a los lados para que el texto quepa.
    const int h = joinLabelHeight(density(), zoom_);
    const int w = std::max(box->rect.w, controlHeight(density()) * 4);
    const int x = box->rect.x + (box->rect.w - w) / 2;
    return {x, box->rect.y + box->rect.h + 2, w, h};
}

void ChainCanvas::syncEyes()
{
    const bool overview = zoom_ < 1.0;
    std::unordered_map<std::uint32_t, bool> wanted, wantedKeys;
    eyeStatus_.clear();
    cardState_.clear();
    if (state_.valid)
        for (const auto& node : state_.nodes)
        {
            if (node.kind != ChainNodeKind::Plugin || !node.plugin.isValid())
                continue;
            const auto* box = geometry_.find(node.id);
            if (box == nullptr)
                continue;
            EyeInput in;
            in.present = true;
            in.open = floating_ != nullptr && floating_->contains(node.plugin);
            in.panicHidden = floating_ != nullptr && floating_->panicHidden(node.plugin);
            in.panicOver = floating_ != nullptr && floating_->panicOver(node.plugin);
            in.missing = node.missing;
            if (editorLookup && !node.missing)
            {
                const auto k = editorLookup(node);
                in.unavailable = k.unavailable;
                in.editorKnown = k.known;
                in.hasEditor = k.hasEditor;
            }
            const auto status = eyeStatusFor(in);
            eyeStatus_[node.plugin.value] = status;

            // WS-180 (d): estado del módulo (el mismo `cardStateOf` del Rack si la vista lo da; si no, activo, en
            // bypass o faltante).
            CardState cs = stateLookup ? stateLookup(node) : CardState::Active;
            if (node.missing)
                cs = CardState::Failed;
            else if (cs == CardState::Active && node.shownBypass())
                cs = CardState::Bypass;
            cardState_[node.plugin.value] = cs;
            const auto look = moduleLookFor(cs, node.missing);

            const IRect r = nodeEyeRect(*box, overview);
            auto& eye = eyes_[node.plugin.value];
            if (!eye)
            {
                eye = std::make_unique<ModuleEyeCell>();
                eye->setIcon(Icon::Eye);
                addChildComponent(*eye);
                const PluginId plugin = node.plugin;
                eye->onClick = [this, plugin]
                {
                    if (onEye)
                        onEye(plugin);
                };
                // WS-180 (d): la pulsacion larga sobre el ojo explica el nodo, como en el cuerpo (y no abre nada al
                // soltar).
                eye->onLongPress = [this, plugin]
                {
                    if (onLongPress)
                        onLongPress(Hit{HitKind::Node, makeNodeId(NodeSpace::Plugin, plugin.value), -1});
                };
            }
            eye->setStyle(theme().mode(), density(), currentTextScale());
            wanted[node.plugin.value] = true;
            help::set(*eye, eyeHelpId(status));
            eye->setAccessibleName(fromStd(eyeAccessibleName(status, node.label)));
            const bool red = status == EyeStatus::PanicHidden || status == EyeStatus::PanicOver;
            eye->setToggled(status == EyeStatus::Open || red);
            eye->setTone(red ? ButtonTone::Danger : ButtonTone::Neutral); // WS-179 (b)
            eye->setInk(moduleEyeLookFor(status));
            eye->setEnabled(eyeEnabled(status));
            // Un ojo apagado no come el toque: vuelve a ser cuerpo del nodo (selecciona, conecta, pulsacion larga).
            eye->setInterceptsMouseClicks(eyeEnabled(status), false);
            if (r.empty())
                eye->setVisible(false);
            else
            {
                eye->setBounds(r.x, r.y, r.w, r.h);
                eye->setVisible(true);
            }

            // La celda del bypass (LED + «ON»/«BYP»): un toque pasa a bypass o lo quita.
            const IRect br = nodeBypassRect(*box, overview);
            auto& cell = bypass_[node.plugin.value];
            if (!cell)
            {
                cell = std::make_unique<ModuleBypassCell>();
                addChildComponent(*cell);
                const PluginId plugin = node.plugin;
                cell->onClick = [this, plugin]
                {
                    if (onBypass)
                        onBypass(plugin);
                };
                cell->onLongPress = [this, plugin]
                {
                    if (onLongPress)
                        onLongPress(Hit{HitKind::Node, makeNodeId(NodeSpace::Plugin, plugin.value), -1});
                };
                help::set(*cell, "chain.node-bypass");
            }
            cell->setStyle(theme().mode(), density(), currentTextScale());
            cell->setLook(look);
            cell->setToggled(cs == CardState::Bypass);
            cell->setEnabled(look.bypassEnabled);
            cell->setInterceptsMouseClicks(look.bypassEnabled, false); // apagada: vuelve a ser cuerpo del nodo
            cell->setAccessibleName(utf8("Bypass de ") + fromStd(node.label));
            if (br.empty())
                cell->setVisible(false);
            else
            {
                cell->setBounds(br.x, br.y, br.w, br.h);
                cell->setVisible(true);
            }

            // WS-204: la celda «KEY» (sólo en el plugin que admite key y a 100 % o más).
            const IRect kr = nodeKeyRect(*box, overview);
            if (node.keyKnown && !kr.empty())
            {
                auto& key = keys_[node.plugin.value];
                if (!key)
                {
                    key = std::make_unique<ModuleKeyCell>();
                    addChildComponent(*key);
                    const PluginId plugin = node.plugin;
                    key->onClick = [this, plugin]
                    {
                        if (onKeyCell)
                            onKeyCell(plugin);
                    };
                    key->onLongPress = [this, plugin]
                    {
                        if (onLongPress)
                            onLongPress(Hit{HitKind::Node, makeNodeId(NodeSpace::Plugin, plugin.value), -1});
                    };
                    help::set(*key, "chain.node-key");
                }
                wantedKeys[node.plugin.value] = true;
                key->setStyle(theme().mode(), density(), currentTextScale());
                key->setOrigins(node.keyOrigins);
                key->setLocked(locked_);
                key->setAccessibleName(node.keyOrigins.empty()
                                           ? utf8("Key de ") + fromStd(node.label) + utf8(": sin key")
                                           : utf8("Key de ") + fromStd(node.label) + utf8(": desde ") +
                                                 fromStd(node.keyOrigins.front()));
                key->setBounds(kr.x, kr.y, kr.w, kr.h);
                key->setVisible(true);
            }
        }
    // WS-163 (a): el selector «Ent 2 ▾» de la Entrada (no hay en un bus ni en la vista general).
    {
        const ChainNodeView* input = nullptr;
        const ChainNodeBox* inputBox = nullptr;
        if (state_.valid)
            for (const auto& node : state_.nodes)
                if (node.kind == ChainNodeKind::Input)
                    if (const auto* box = geometry_.find(node.id); box != nullptr && !box->patchCell.empty())
                    {
                        input = &node;
                        inputBox = box;
                    }
        if (input == nullptr)
        {
            if (patch_)
                patch_->setVisible(false);
        }
        else
        {
            if (!patch_)
            {
                patch_ = std::make_unique<ModulePatchCell>();
                addChildComponent(*patch_);
                patch_->onClick = [this]
                {
                    if (onPatchCell)
                        onPatchCell();
                };
                patch_->onLongPress = [this]
                {
                    if (onLongPress && !state_.nodes.empty())
                        for (const auto& n : state_.nodes)
                            if (n.kind == ChainNodeKind::Input)
                                onLongPress(Hit{HitKind::Node, n.id, -1});
                };
                help::set(*patch_, "chain.node-patch");
            }
            patch_->setStyle(theme().mode(), density(), currentTextScale());
            patch_->setFramed(true); // WS-226: el selector es una caja con margen dentro del nodo
            patch_->setPort(fromStd(inputSelectorText(*input)));
            patch_->setLocked(locked_);
            patch_->setAccessibleName(utf8("Entrada del canal, ") + fromStd(inputSelectorText(*input)) +
                                      utf8(", abre el men\xc3\xba de entradas"));
            const IRect r = inputBox->patchCell;
            patch_->setBounds(r.x, r.y, r.w, r.h);
            patch_->setVisible(true);
        }
    }
    // WS-214: el selector de la salida del canal en el nodo SALIDA (el fin de canal, antes «FIN»)
    {
        const ChainNodeBox* preBox = nullptr;
        if (state_.valid)
            for (const auto& node : state_.nodes)
                if (node.kind == ChainNodeKind::Pre)
                    if (const auto* box = geometry_.find(node.id); box != nullptr && !box->routeCell.empty())
                        preBox = box;
        if (preBox == nullptr)
        {
            if (route_)
                route_->setVisible(false);
        }
        else
        {
            if (!route_)
            {
                route_ = std::make_unique<ModulePatchCell>();
                addChildComponent(*route_);
                route_->onClick = [this]
                {
                    if (onRouteCell)
                        onRouteCell();
                };
                route_->onLongPress = [this]
                {
                    if (onLongPress)
                        for (const auto& n : state_.nodes)
                            if (n.kind == ChainNodeKind::Pre)
                                onLongPress(Hit{HitKind::Node, n.id, -1});
                };
                help::set(*route_, "chain.node-route");
            }
            route_->setStyle(theme().mode(), density(), currentTextScale());
            route_->setFramed(true); // WS-226
            route_->setPort(routeText_);
            route_->setLocked(locked_);
            route_->setAccessibleName(routeAccessibleName());
            const IRect r = preBox->routeCell;
            route_->setBounds(r.x, r.y, r.w, r.h);
            route_->setVisible(true);
        }
    }
    // Las celdas de nodos que ya no están: se retiran y se destruyen en el siguiente turno (una celda puede estar
    // ejecutando su propio onClick cuando llega la baja del nodo).
    std::vector<std::unique_ptr<juce::Component>> gone;
    for (auto it = eyes_.begin(); it != eyes_.end();)
    {
        if (wanted.count(it->first) == 0)
        {
            removeChildComponent(it->second.get());
            gone.push_back(std::move(it->second));
            it = eyes_.erase(it);
        }
        else
            ++it;
    }
    for (auto it = bypass_.begin(); it != bypass_.end();)
    {
        if (wanted.count(it->first) == 0)
        {
            removeChildComponent(it->second.get());
            gone.push_back(std::move(it->second));
            it = bypass_.erase(it);
        }
        else
            ++it;
    }
    for (auto it = keys_.begin(); it != keys_.end();)
    {
        if (wantedKeys.count(it->first) == 0)
        {
            removeChildComponent(it->second.get());
            gone.push_back(std::move(it->second));
            it = keys_.erase(it);
        }
        else
            ++it;
    }
    if (!gone.empty())
    {
        auto holder = std::make_shared<std::vector<std::unique_ptr<juce::Component>>>(std::move(gone));
        juce::MessageManager::callAsync([holder]() mutable { holder->clear(); });
    }
}

ModulePatchCell* ChainCanvas::routeCellFor(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Pre || !route_ || !route_->isVisible())
        return nullptr;
    return route_.get();
}

juce::String ChainCanvas::routeAccessibleName() const
{
    auto name = utf8("Salida del canal, ") + routeText_;
    if (const auto latency = outputLatencyCaption(state_); !latency.empty())
        name += utf8(", latencia del canal ") + fromStd(latency);
    if (const auto qualifier = outputLatencyQualifier(state_); !qualifier.empty())
        name += utf8(" ") + fromStd(qualifier);
    return name + utf8(", abre la lista de salidas");
}

void ChainCanvas::setRouteText(const juce::String& text)
{
    if (routeText_ == text)
        return;
    routeText_ = text;
    if (route_)
    {
        route_->setPort(routeText_);
        route_->setAccessibleName(routeAccessibleName());
        route_->repaint();
    }
}

void ChainCanvas::setInputGainLine(const InputGainLine& line)
{
    const bool shapeChanged = line.shown != gainLine_;
    const bool valueChanged = line.db != gainLineDb_;
    gainLine_ = line.shown;
    gainLineDb_ = line.db;
    if (shapeChanged && computed_)
    {
        recompute(); // la geometría gana (o pierde) la zona de la línea
        repaint();
    }
    else if (valueChanged && gainLine_)
        repaint();
}

void ChainCanvas::setState(const ChainState& state)
{
    // WS-180 (d): con el mismo grafo (p. ej. al seleccionar un nodo) no se recalculan la geometría ni los cables; sólo
    // se repone el estado de los módulos (el de los slots puede haber cambiado sin que cambie el grafo).
    const bool same = computed_ && state == state_;
    state_ = state;
    if (same)
        syncEyes();
    else
        recompute();
    repaint();
}

void ChainCanvas::setZoom(double zoom)
{
    zoom_ = zoom;
    recompute();
    repaint();
}

void ChainCanvas::setSelection(NodeId node, int edge)
{
    if (node == selectedNode_ && edge == selectedEdge_)
        return;
    selectedNode_ = node;
    selectedEdge_ = edge;
    rebuildSelectedCable();
    repaint();
}

void ChainCanvas::setDraft(NodeId source)
{
    if (source == draftSource_)
        return;
    draftSource_ = source;
    repaint();
}

void ChainCanvas::setLocked(bool locked)
{
    if (locked == locked_)
        return;
    locked_ = locked;
    for (auto& [id, key] : keys_)
        key->setLocked(locked_); // WS-204
    if (patch_)
        patch_->setLocked(locked_); // WS-163 (a)
    repaint();
}

int ChainCanvas::edgeTolerance() const
{
    return controlHeight(density()) / 2;
}

Hit ChainCanvas::hitAt(IPoint p) const
{
    auto hit = backlinedsp::ui::hitTest(state_, geometry_, p, edgeTolerance());
    // Vista general (zoom < 100 %): los puertos y menús miden menos de un objetivo táctil, así que no se ofrecen; tocar
    // cerca de uno cuenta como tocar el nodo.
    if (zoom_ < 1.0 &&
        (hit.kind == HitKind::MenuButton || hit.kind == HitKind::OutPort || hit.kind == HitKind::InPortMain ||
         hit.kind == HitKind::InPortKey || hit.kind == HitKind::KeyCell || hit.kind == HitKind::PatchCell ||
         hit.kind == HitKind::GainCell || hit.kind == HitKind::RouteCell))
        hit.kind = HitKind::Node;
    return hit;
}

std::optional<help::PointHelp> ChainCanvas::helpAt(juce::Point<int> local) const
{
    const auto hit = hitAt({local.x, local.y});
    const auto avoid = helpAvoid ? helpAvoid() : juce::Rectangle<int>();
    if (hit.kind == HitKind::Edge)
    {
        if (hit.edge < 0 || hit.edge >= static_cast<int>(state_.edges.size()))
            return std::nullopt;
        const auto tol = edgeTolerance();
        return help::PointHelp{fromStd(edgeHoverText(state_, state_.edges[static_cast<std::size_t>(hit.edge)])),
                               juce::Rectangle<int>(local.x - tol, local.y - tol, 2 * tol, 2 * tol), avoid};
    }
    if (hit.kind == HitKind::None)
        return std::nullopt;
    const auto* node = state_.findNode(hit.node);
    if (node == nullptr)
        return std::nullopt;
    if (hit.kind == HitKind::InPortKey || hit.kind == HitKind::KeyCell)
    {
        // WS-204: el puerto key y la celda «KEY» explican cómo se elige la key.
        const auto* box = geometry_.find(hit.node);
        const IRect zone = box == nullptr ? IRect{} : (hit.kind == HitKind::KeyCell ? box->keyCell : box->inKeyZone);
        if (const auto* entry = help::find(hit.kind == HitKind::KeyCell ? "chain.node-key" : "chain.key-port"))
            return help::PointHelp{juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size())),
                                   juce::Rectangle<int>(zone.x, zone.y, zone.w, zone.h), avoid};
    }
    if (hit.kind == HitKind::PatchCell)
    {
        // WS-163 (a): el selector de la Entrada explica cómo se elige la entrada.
        const auto* box = geometry_.find(hit.node);
        const IRect zone = box == nullptr ? IRect{} : box->patchCell;
        if (const auto* entry = help::find("chain.node-patch"))
            return help::PointHelp{juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size())),
                                   juce::Rectangle<int>(zone.x, zone.y, zone.w, zone.h), avoid};
    }
    if (hit.kind == HitKind::RouteCell)
    {
        // WS-214: el selector del fin de canal explica por dónde sale el canal y que se cambia aquí
        const auto* box = geometry_.find(hit.node);
        const IRect zone = box == nullptr ? IRect{} : box->routeCell;
        if (const auto* entry = help::find("chain.node-route"))
            return help::PointHelp{juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size())),
                                   juce::Rectangle<int>(zone.x, zone.y, zone.w, zone.h), avoid};
    }
    if (hit.kind == HitKind::GainCell)
    {
        // WS-214: la línea de ganancia de la Entrada explica de qué ganancia es y dónde se cambia
        const auto* box = geometry_.find(hit.node);
        const IRect zone = box == nullptr ? IRect{} : box->gainCell;
        if (const auto* entry = help::find("chain.node-gain-line"))
            return help::PointHelp{juce::String::fromUTF8(entry->text.data(), static_cast<int>(entry->text.size())),
                                   juce::Rectangle<int>(zone.x, zone.y, zone.w, zone.h), avoid};
    }
    juce::Rectangle<int> anchor;
    if (const auto* box = geometry_.find(hit.node))
        anchor = {box->rect.x, box->rect.y, box->rect.w, box->rect.h};
    return help::PointHelp{fromStd(nodeHoverText(*node, state_.isBus)), anchor, avoid};
}

void ChainCanvas::mouseDown(const juce::MouseEvent& e)
{
    downScreen_ = e.getScreenPosition();
    holdFired_ = false;
    holdHit_ = hitAt({e.getPosition().x, e.getPosition().y});
    hold_.stopTimer();
    if (holdHit_.kind != HitKind::None && onLongPress)
        hold_.startTimer(kLongPressMs);
}

void ChainCanvas::mouseDrag(const juce::MouseEvent& e)
{
    if (e.getScreenPosition().getDistanceFrom(downScreen_) > 10)
        hold_.stopTimer();
}

void ChainCanvas::mouseUp(const juce::MouseEvent& e)
{
    hold_.stopTimer();
    if (holdFired_) // la pulsación larga ya explicó el nodo: soltar no es un toque
    {
        holdFired_ = false;
        return;
    }
    // Un toque es un contacto que apenas se movió en pantalla; arrastrar desplaza el lienzo (Viewport).
    if (e.getScreenPosition().getDistanceFrom(downScreen_) > 10)
        return;
    if (onHit)
        onHit(hitAt({e.getPosition().x, e.getPosition().y}));
}

void ChainCanvas::mouseMagnify(const juce::MouseEvent&, float scaleFactor)
{
    if (onMagnify)
        onMagnify(scaleFactor);
}

void ChainCanvas::setThumbnail(PluginId plugin, juce::Image image)
{
    const auto it = thumbs_.find(plugin.value);
    const bool had = it != thumbs_.end();
    if (!image.isValid())
    {
        if (!had)
            return;
        thumbs_.erase(it);
    }
    else
    {
        if (had && it->second == image)
            return;
        thumbs_[plugin.value] = std::move(image);
    }
    // WS-210: sólo el módulo alto pinta la imagen del editor; sin él (WS-180 d) la identidad es el dibujo de trazo.
    if (!tallModules_)
        return;
    for (const auto& node : state_.nodes)
        if (node.kind == ChainNodeKind::Plugin && node.plugin == plugin)
            if (const auto* box = geometry_.find(node.id); box != nullptr && box->tall)
                repaint(juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h));
}

bool ChainCanvas::hasThumbnail(PluginId plugin) const
{
    return thumbs_.count(plugin.value) != 0;
}

void ChainCanvas::setTallModules(bool tall)
{
    if (tall == tallModules_)
        return;
    tallModules_ = tall;
    recompute();
    repaint();
}

bool ChainCanvas::paintsThumbnail(NodeId node) const
{
    const auto* n = state_.findNode(node);
    const auto* box = geometry_.find(node);
    if (n == nullptr || box == nullptr || n->kind != ChainNodeKind::Plugin || !box->tall)
        return false;
    const auto it = thumbs_.find(n->plugin.value);
    return it != thumbs_.end() && it->second.isValid();
}

IRect ChainCanvas::meterRect(NodeId node) const
{
    const auto* box = geometry_.find(node);
    if (box == nullptr || box->kind != ChainNodeKind::Plugin || zoom_ < 1.0)
        return {};
    return nodeParts(*box, false).meter;
}

bool ChainCanvas::setLevel(PluginId plugin, std::optional<MeterLevels> level)
{
    const auto it = levels_.find(plugin.value);
    const IRect r = meterRect(makeNodeId(NodeSpace::Plugin, plugin.value));
    bool visible = false; // ¿cambia lo que se ve?
    if (!level)
    {
        if (it == levels_.end())
            return false;
        levels_.erase(it);
        visible = true;
    }
    else if (it == levels_.end())
    {
        levels_[plugin.value] = *level;
        visible = true;
    }
    else
    {
        // El medidor mide `r.w` px: si el pico cae en el mismo píxel y la misma zona no hay nada que repintar.
        const int before = dbToPixels(it->second.peakDb, std::max(r.w, 1));
        const int after = dbToPixels(level->peakDb, std::max(r.w, 1));
        visible = before != after || zoneForDb(it->second.peakDb) != zoneForDb(level->peakDb);
        it->second = *level;
    }
    if (visible && !r.empty())
        repaint(juce::Rectangle<int>(r.x, r.y, r.w, r.h));
    return visible;
}

std::optional<MeterLevels> ChainCanvas::levelOf(PluginId plugin) const
{
    const auto it = levels_.find(plugin.value);
    if (it == levels_.end())
        return std::nullopt;
    return it->second;
}

// ---- WS-180 (d): cables precalculados. Los trazados (la curva, su trazo con el grosor o los trazos, la punta) se
// calculan al cambiar el grafo, el zoom o el tema, no en cada pintado: pintar un cable es rellenar un `juce::Path`.
namespace
{
void strokeInto(juce::Path& out, const juce::Path& centre, const CableStroke& stroke)
{
    const juce::PathStrokeType type(stroke.width, juce::PathStrokeType::curved, juce::PathStrokeType::butt);
    if (stroke.dashed)
    {
        const float dashes[] = {stroke.dash, stroke.gap};
        type.createDashedStroke(out, centre, dashes, 2);
    }
    else
    {
        type.createStrokedPath(out, centre);
    }
}

juce::Path chevronAt(IPoint end, int portR)
{
    // Punta abierta (maqueta: «M x-9 y-6 L x y L x-9 y+6») que termina en el borde del puerto, para que se vea.
    const float tipX = static_cast<float>(end.x - portR - 2);
    const float tipY = static_cast<float>(end.y);
    juce::Path p;
    p.startNewSubPath(tipX - 9.0f, tipY - 6.0f);
    p.lineTo(tipX, tipY);
    p.lineTo(tipX - 9.0f, tipY + 6.0f);
    return p;
}

void strokeChevron(juce::Path& out, const juce::Path& chevron, float width)
{
    juce::PathStrokeType(width, juce::PathStrokeType::mitered, juce::PathStrokeType::butt)
        .createStrokedPath(out, chevron);
}
} // namespace

std::uint32_t ChainCanvas::cableColour(CableKind kind, bool selected) const
{
    const auto tk = tokensFor(theme().mode());
    if (selected)
        return tk.accent;
    switch (kind)
    {
    case CableKind::Main:
        return tk.fg2;
    case CableKind::Fixed:
        return tk.lineStrong;
    case CableKind::Key:
        return theme().stateFill(ControlState::Safe).getARGB(); // la key conserva su color (y sus trazos largos)
    case CableKind::Bypassed:
        return tk.bypass;
    }
    return tk.fg2;
}

void ChainCanvas::rebuildCables()
{
    ++cableRebuilds_;
    cables_.assign(state_.edges.size(), {});
    selectedBody_.clear();
    selectedHalo_.clear();
    selectedArrow_.clear();
    if (!state_.valid)
        return;
    const int pr = portRadius(density());
    const auto font = theme().monoFont(density());
    for (std::size_t i = 0; i < state_.edges.size(); ++i)
    {
        const auto& edge = state_.edges[i];
        if (geometry_.find(edge.from) == nullptr || geometry_.find(edge.to) == nullptr)
            continue;
        auto& c = cables_[i];
        c.valid = true;
        c.kind = cableKindFor(state_, edge);
        const IPoint s = edgeStart(geometry_, edge);
        const IPoint e = edgeEnd(geometry_, edge);
        const Bezier curve = edgeCurve(s, e);
        c.centre.startNewSubPath(toPoint(curve.p0));
        c.centre.cubicTo(toPoint(curve.c1), toPoint(curve.c2), toPoint(curve.p3));
        c.chevron = chevronAt(e, pr);
        const auto stroke = cableStrokeFor(c.kind, false);
        strokeInto(c.body, c.centre, stroke);
        strokeChevron(c.arrow, c.chevron, stroke.width);
        // Zona a repintar: la curva y la punta, con el grosor del seleccionado y su halo.
        c.bounds = c.centre.getBounds().getSmallestIntegerContainer().expanded(8);
        c.bounds = c.bounds.getUnion(c.chevron.getBounds().getSmallestIntegerContainer().expanded(8));

        if (edge.pdcDelayMs >= 0.05f)
            c.label = juce::String::fromUTF8(
                (formatNumberText(static_cast<double>(edge.pdcDelayMs), 1, true) + " ms").c_str()); // WS-140
        else if (edge.port == InputPort::Sidechain)
            c.label = "KEY";
        if (c.label.isNotEmpty())
        {
            const int w = juce::GlyphArrangement::getStringWidthInt(font, c.label) + 10;
            const int h = metricsFor(density()).fontHeight + 6;
            // WS-203: la etiqueta se pone donde no tape el texto de un nodo: a mitad de camino si está libre y, si no,
            // en el primer punto del cable (probando desde el centro hacia los extremos) que no cruza ningún nodo.
            const auto freeOfNodes = [&](const IRect& r)
            {
                return std::none_of(geometry_.boxes.begin(), geometry_.boxes.end(),
                                    [&](const ChainNodeBox& box)
                                    {
                                        return r.x < box.rect.x + box.rect.w + 2 && box.rect.x < r.x + r.w + 2 &&
                                               r.y < box.rect.y + box.rect.h + 2 && box.rect.y < r.y + r.h + 2;
                                    });
            };
            const auto fitsBetweenPorts = [&](const IPoint& p)
            { return p.x - w / 2 > s.x + pr + 2 && p.x + w / 2 < e.x - pr - 2; };
            IPoint mid = bezierAt(curve, 0.5);
            bool placed = false;
            for (const double t : {0.5, 0.4, 0.6, 0.3, 0.7, 0.2, 0.8})
            {
                const IPoint candidate = bezierAt(curve, t);
                if (fitsBetweenPorts(candidate) && freeOfNodes({candidate.x - w / 2, candidate.y - h / 2, w, h}))
                {
                    mid = candidate;
                    placed = true;
                    break;
                }
            }
            c.labelRect = {mid.x - w / 2, mid.y - h / 2, w, h};
            // En un cable corto la etiqueta a mitad de camino taparía los puertos o sus zonas táctiles: se sube por
            // encima de lo más alto de los dos nodos que une (ahí no hay zona de puerto de ninguno de los dos).
            if (!placed && (mid.x - w / 2 <= s.x + pr + 2 || mid.x + w / 2 >= e.x - pr - 2))
            {
                const auto* from = geometry_.find(edge.from);
                const auto* to = geometry_.find(edge.to);
                const int top = std::min(from->rect.y, to->rect.y);
                c.labelRect.setY(std::max(top - h - 3, 0));
            }
            c.bounds = c.bounds.getUnion(c.labelRect.expanded(2));
        }
    }

    // WS-217 (D4): con varias ramas los rótulos de los cables que llegan a una misma unión caen en el mismo sitio y
    // pisan entre sí y al «N ramas · PDC». Se queda el más importante (la key y luego el retardo mayor) y se omite el
    // que choca, como las marcas del fader.
    std::vector<CableLabelCandidate> candidates(cables_.size());
    for (std::size_t i = 0; i < cables_.size(); ++i)
    {
        const auto& c = cables_[i];
        if (!c.valid || c.label.isEmpty())
            continue;
        const auto& edge = state_.edges[i];
        candidates[i].rect = {c.labelRect.getX(), c.labelRect.getY(), c.labelRect.getWidth(), c.labelRect.getHeight()};
        candidates[i].priority =
            edge.port == InputPort::Sidechain ? 1000000 : static_cast<int>(std::lround(edge.pdcDelayMs * 100.0f));
    }
    std::vector<IRect> captions;
    for (const auto& node : state_.nodes)
        if (const auto* box = geometry_.find(node.id))
        {
            const auto r = joinLabelRect(state_, *box, joinLabelHeight(density(), zoom_), zoom_ < 1.0);
            if (!r.empty() && !joinCaption(state_, node).empty())
                captions.push_back(r);
        }
    const auto keep = chooseCableLabels(candidates, captions);
    for (std::size_t i = 0; i < cables_.size(); ++i)
        if (cables_[i].valid && cables_[i].label.isNotEmpty() && !keep[i])
        {
            cables_[i].label = {};
            cables_[i].labelRect = {};
        }
    rebuildSelectedCable();
}

void ChainCanvas::rebuildSelectedCable()
{
    selectedBody_.clear();
    selectedHalo_.clear();
    selectedArrow_.clear();
    if (selectedEdge_ < 0 || selectedEdge_ >= static_cast<int>(cables_.size()) ||
        !cables_[static_cast<std::size_t>(selectedEdge_)].valid)
        return;
    const auto& c = cables_[static_cast<std::size_t>(selectedEdge_)];
    const auto stroke = cableStrokeFor(c.kind, true);
    strokeInto(selectedBody_, c.centre, stroke);
    // Halo del color del fondo bajo el cable seleccionado: lo separa de los cables que cruza.
    auto halo = stroke;
    halo.width += 6.0f;
    halo.dashed = false;
    strokeInto(selectedHalo_, c.centre, halo);
    strokeChevron(selectedArrow_, c.chevron, stroke.width);
}

void ChainCanvas::paintEdge(juce::Graphics& g, std::size_t index, bool selected) const
{
    const auto& c = cables_[index];
    if (!c.valid)
        return;
    const auto tk = tokensFor(theme().mode());
    if (selected)
    {
        g.setColour(juce::Colour(static_cast<juce::uint32>(tk.bg)));
        g.fillPath(selectedHalo_);
    }
    g.setColour(juce::Colour(static_cast<juce::uint32>(cableColour(c.kind, selected))));
    g.fillPath(selected ? selectedBody_ : c.body);
    g.fillPath(selected ? selectedArrow_ : c.arrow);
}

void ChainCanvas::paintEdgeLabel(juce::Graphics& g, std::size_t index, bool selected) const
{
    // Etiqueta a mitad del cable: retardo que insertaría el PDC, o "SC" en una key. Va por encima de los nodos.
    const auto& c = cables_[index];
    if (!c.valid || c.label.isEmpty())
        return;
    const auto tk = tokensFor(theme().mode());
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const auto r = c.labelRect.toFloat();
    g.setColour(col(tk.bg));
    g.fillRect(r);
    g.setColour(col(cableColour(c.kind, selected)));
    g.drawRect(r, 1.0f);
    g.setFont(theme().monoFont(density()));
    g.setColour(col(tk.fg));
    g.drawFittedText(c.label, c.labelRect, juce::Justification::centred, 1);
}

void ChainCanvas::paintMeter(juce::Graphics& g, const IRect& r, const MeterLevels& level) const
{
    const auto tk = tokensFor(theme().mode());
    const auto p = theme().palette();
    const juce::Rectangle<float> track(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w),
                                       static_cast<float>(r.h));
    g.setColour(juce::Colour(static_cast<juce::uint32>(tk.meterTrack)));
    g.fillRect(track);
    const int px = dbToPixels(level.peakDb, r.w);
    if (px <= 0)
        return;
    const auto zone = zoneForDb(level.peakDb);
    g.setColour(
        Theme::colour(zone == MeterZone::Red ? p.meterRed : (zone == MeterZone::Amber ? p.meterAmber : p.meterGreen)));
    g.fillRect(track.withWidth(static_cast<float>(px)));
}

/// Texto del estado cuando no es activo ni bypass (el LED ya dice «CARGA», «FALLO», «FALTA» o «LÍM.»).
std::vector<juce::String> stateCaptionOptions(CardState state, bool missing)
{
    // De la más completa a la más corta: la meta del módulo mide ~116 px en Normal y se elige la primera que cabe.
    switch (state)
    {
    case CardState::Loading:
        return {utf8("Cargando\xe2\x80\xa6 (en seco)"), utf8("Cargando\xe2\x80\xa6")};
    case CardState::Failed:
        if (missing)
            return {utf8("Falta el plugin"), utf8("Falta")};
        return {utf8("No se pudo cargar"), utf8("Fall\xc3\xb3 la carga"), utf8("Fall\xc3\xb3")};
    case CardState::Sanitized:
        return {utf8("Salida silenciada (NaN)"), utf8("Silenciado (NaN)"), utf8("NaN")};
    case CardState::Inactive:
        return {utf8("L\xc3\xadmite de Free"), utf8("L\xc3\xadmite")};
    default:
        return {};
    }
}

juce::String stateCaption(CardState state, bool missing)
{
    const auto options = stateCaptionOptions(state, missing);
    return options.empty() ? juce::String() : options.front();
}

namespace
{
/// El estado del nodo sin lo que ya dicen el LED y el nombre tachado (BYPASS y FALTA): queda la insignia de la key.
std::string statusWithoutLedWords(const std::string& text)
{
    std::string out;
    std::size_t pos = 0;
    const std::string sep = " \xC2\xB7 ";
    while (pos <= text.size())
    {
        const auto next = text.find(sep, pos);
        const auto part = text.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        if (!part.empty() && part != "BYPASS" && part != "FALTA")
            out += (out.empty() ? "" : sep) + part;
        if (next == std::string::npos)
            break;
        pos = next + sep.size();
    }
    return out;
}

/// La meta de un nodo que no es plugin sin el tipo que ya lleva la banda («ENVÍO · post-fader · +0,0 dB» -> «post-fader
/// · ...»).
std::string metaWithoutKind(const std::string& meta, const std::string& kind)
{
    if (meta == kind)
        return {};
    const auto prefix = kind + " \xC2\xB7 ";
    return meta.rfind(prefix, 0) == 0 ? meta.substr(prefix.size()) : meta;
}
} // namespace

CardState ChainCanvas::cardStateOfNode(NodeId node) const
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return CardState::Active;
    const auto it = cardState_.find(n->plugin.value);
    return it != cardState_.end() ? it->second : CardState::Active;
}

void ChainCanvas::paintNode(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const
{
    const auto tk = tokensFor(theme().mode());
    const auto fin = theme().finish();
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const bool selected = node.id == selectedNode_;
    const bool plugin = node.kind == ChainNodeKind::Plugin;
    const bool overview = zoom_ < 1.0;
    const auto parts = nodeParts(box, overview);
    const auto status = nodeStatus(state_, node);
    const auto rectOf = [](const IRect& r) { return juce::Rectangle<int>(r.x, r.y, r.w, r.h); };
    const auto& fonts = FontRegistry::instance();
    const float radius = static_cast<float>(radius_);
    const auto outer = toFloat(box.rect);
    const std::uint32_t border = fin.controlBorderStrong ? tk.lineStrong : tk.line;
    const CardState cs = cardStateOfNode(node.id);
    const bool plain = cs == CardState::Active || cs == CardState::Bypass;
    const auto look = plugin ? moduleLookFor(cs, node.missing) : ModuleLook{};

    if (node.kind == ChainNodeKind::Sum)
    {
        // WS-163 (a): la unión del motor se dibuja como un punto ⊕ (sin caja de 6 x ctl): un aro con un más dentro, con
        // un cable corto a cada puerto. El rótulo «2 ramas» lo pone `paintJoin`.
        const auto centre = outer.getCentre();
        const float r = std::max(std::min(outer.getHeight() * 0.40f, outer.getWidth() * 0.25f), 6.0f);
        g.setColour(col(tk.lineStrong));
        g.fillRect(outer.getX(), centre.y - 1.0f, outer.getWidth(), 2.0f);
        g.setColour(col(selected ? tk.accentTint : tk.surface));
        g.fillEllipse(centre.x - r, centre.y - r, 2.0f * r, 2.0f * r);
        g.setColour(selected ? col(tk.accent) : col(tk.fg2));
        g.drawEllipse(centre.x - r, centre.y - r, 2.0f * r, 2.0f * r, selected ? 3.0f : 2.0f);
        g.setColour(col(tk.fg));
        const float arm = r * 0.55f;
        g.drawLine(centre.x - arm, centre.y, centre.x + arm, centre.y, 2.0f);
        g.drawLine(centre.x, centre.y - arm, centre.x, centre.y + arm, 2.0f);
        return;
    }

    // Cuerpo del nodo: `surface` (la maqueta: p1) con borde `lineStrong`; seleccionado, `accent` de 2 px.
    g.setColour(col(tk.surface));
    g.fillRoundedRectangle(outer, radius);

    const auto metaFont = fonts.consoleFont(ConsoleRole::Stat, density());
    const auto captionFont = fonts.consoleFont(ConsoleRole::Caption, density());
    const auto nameFont = fonts.font(TypeRole::BodyStrong, density());

    if (overview)
    {
        // Vista general (zoom < 100 %): sin celdas, medidor ni botón "...". Título y una sola línea de detalle: el
        // estado importante (insignia de sidechain, bypass, falta, mute) tiene prioridad sobre el tipo y la latencia.
        g.setColour(selected ? col(tk.accent) : col(tk.lineStrong));
        g.drawRoundedRectangle(outer.reduced(selected ? 1.0f : 0.5f), radius, selected ? 2.0f : 1.0f);
        const auto statusColour = [&]() -> juce::Colour
        {
            switch (status.chip)
            {
            case NodeChip::Missing:
            case NodeChip::SendMute:
                return col(tk.dangerText);
            case NodeChip::Bypass:
                return col(tk.bypassText);
            case NodeChip::SidechainIn:
                return col(tk.accentText);
            default:
                return col(tk.fg3);
            }
        }();
        const bool statusImportant = status.chip != NodeChip::None && status.chip != NodeChip::Sidechain;
        g.setColour(node.missing ? col(tk.dangerText) : col(tk.fg));
        g.setFont(nameFont);
        g.drawText(fromStd(node.label), rectOf(parts.title), juce::Justification::centredLeft, true);
        g.setFont(captionFont);
        g.setColour(statusImportant ? statusColour : col(tk.fg2));
        g.drawText(statusImportant ? fromStd(status.text) : fromStd(nodeMetaText(state_, node)), rectOf(parts.meta),
                   juce::Justification::centredLeft, true);
        return;
    }

    const auto vline = [&](int x, int y0, int y1, std::uint32_t c, float alpha = 1.0f)
    {
        g.setColour(col(c).withMultipliedAlpha(alpha));
        g.fillRect(x, y0, 1, y1 - y0);
    };
    const auto hline = [&](int x0, int x1, int y, std::uint32_t c)
    {
        g.setColour(col(c));
        g.fillRect(x0, y, x1 - x0, 1);
    };
    const auto moreIcon = [&](const IRect& cell)
    {
        // WS-226: el glifo crece con la celda más pequeña de sus lados (en una celda alta de `ctl` de ancho, el de
        // siempre)
        const float side = static_cast<float>(std::clamp(
            std::min(box.ctl > 0 ? std::max(box.ctl, cell.h / 2) : cell.h, cell.w > 0 ? cell.w : cell.h) / 2, 16, 28));
        drawIcon(g, Icon::More, toFloat(cell).withSizeKeepingCentre(side, side), col(tk.fg));
    };

    if (plugin)
    {
        // El módulo de la dirección A, dentro de los carriles de los puertos: bypass | nombre | «...» sobre el ojo.
        const auto module = toFloat(parts.module);
        g.setColour(col(selected ? tk.accentTint : tk.surface2));
        g.fillRect(module);
        if (look.stripes)
            paintModuleStripes(g, module, 0.0f, tk);
        const bool bypassed = cs == CardState::Bypass;
        const std::uint32_t sepColour = bypassed ? tk.bypass : border;
        vline(parts.bypass.right() - 1, parts.module.y, parts.module.bottom(), sepColour, bypassed ? 0.55f : 1.0f);
        if (!box.menuButton.empty())
        {
            vline(box.menuButton.x, parts.module.y, parts.module.bottom(), border);
            hline(box.menuButton.x, parts.module.right(), box.menuButton.bottom() - 1, border);
        }
        if (bypassed || cs == CardState::Failed)
        {
            g.setColour(col(bypassed ? tk.bypass : tk.danger));
            g.drawRect(module, 1.0f);
        }
    }
    else
    {
        // Banda con el símbolo y el tipo en mayúsculas espaciadas; «...» en su celda a la derecha de la banda.
        g.setColour(col(tk.surface3));
        g.fillRect(rectOf(parts.header).toFloat());
        hline(parts.header.x, parts.header.right(), parts.header.bottom() - 1, tk.line);
        if (!box.menuButton.empty())
        {
            g.setColour(col(tk.surface2));
            g.fillRect(toFloat(box.menuButton));
            vline(box.menuButton.x, box.menuButton.y, box.menuButton.bottom(), border);
            hline(box.menuButton.x, box.menuButton.right(), box.menuButton.bottom() - 1, border);
        }
    }
    g.setColour(selected ? col(tk.accent) : col(tk.lineStrong));
    g.drawRoundedRectangle(outer.reduced(selected ? 1.0f : 0.5f), radius, selected ? 2.0f : 1.0f);
    if (!box.menuButton.empty())
        moreIcon(box.menuButton);

    const auto statusColour = [&]() -> juce::Colour
    {
        switch (status.chip)
        {
        case NodeChip::Missing:
        case NodeChip::SendMute:
            return col(tk.dangerText);
        case NodeChip::Bypass:
            return col(tk.bypassText);
        case NodeChip::SidechainIn:
            return col(tk.accentText);
        default:
            return col(tk.fg3);
        }
    }();

    if (plugin)
    {
        // Nombre (tachado en bypass), meta, estado y miniatura de trazo.
        std::uint32_t nameInk = tk.fg;
        if (look.strike)
            nameInk = tk.bypassText;
        else if (cs == CardState::Failed)
            nameInk = tk.dangerText;
        else if (look.dimName)
            nameInk = tk.fg2;
        g.setColour(col(nameInk));
        g.setFont(nameFont);
        const auto label = fromStd(node.label);
        g.drawText(label, rectOf(parts.title), juce::Justification::centredLeft, true);
        if (look.strike)
        {
            const int tw = std::min(juce::GlyphArrangement::getStringWidthInt(nameFont, label), parts.title.w);
            g.fillRect(parts.title.x, parts.title.y + parts.title.h / 2, tw, 2);
        }
        // Meta: la línea completa, o sin la ruta del motor, o sin la unidad, según quepa.
        juce::String meta;
        if (plain)
        {
            const std::string full = nodeMetaText(state_, node);
            std::string noRoute = full;
            if (const auto at = noRoute.find(" \xC2\xB7 ruta"); at != std::string::npos)
                noRoute.resize(at);
            std::string noUnit = noRoute;
            if (noUnit.size() > 3 && noUnit.compare(noUnit.size() - 3, 3, " ms") == 0)
                noUnit.resize(noUnit.size() - 3);
            const std::string* options[] = {&full, &noRoute, &noUnit};
            for (const auto* c : options)
            {
                meta = fromStd(*c);
                if (juce::GlyphArrangement::getStringWidthInt(metaFont, meta) <= parts.meta.w)
                    break;
            }
        }
        else
        {
            // WS-204: el estado se lee entero aunque la meta sea estrecha: la primera variante que cabe.
            const auto options = stateCaptionOptions(cs, node.missing);
            for (const auto& option : options)
            {
                meta = option;
                if (juce::GlyphArrangement::getStringWidthInt(metaFont, meta) <= parts.meta.w)
                    break;
            }
        }
        g.setFont(metaFont);
        g.setColour(col(cs == CardState::Failed || cs == CardState::Sanitized
                            ? tk.dangerText
                            : (cs == CardState::Bypass || cs == CardState::Loading ? tk.fg2 : tk.fg3)));
        g.drawText(meta, rectOf(parts.meta), juce::Justification::centredLeft, true);
        const auto statusText = statusWithoutLedWords(status.text);
        if (!statusText.empty())
        {
            g.setFont(captionFont);
            g.setColour(node.badge.empty() ? col(tk.fg3) : col(tk.accentText)); // «KEY <- 3 Bombo» en el acento
            g.drawText(fromStd(statusText), rectOf(parts.status), juce::Justification::centredLeft, true);
        }
        if (!parts.identity.empty())
        {
            if (box.tall)
            {
                paintBigIdentity(g, node, parts.identity,
                                 cs); // WS-210: la miniatura del editor o el dibujo a tamaño grande
            }
            else
            {
                const auto sketch = plain ? moduleSketchFor(node.family, node.label) : ModuleSketch::Plate;
                paintModuleSketch(g, rectOf(parts.identity), sketch, tk, border, cs != CardState::Active,
                                  fromStd(nodeGlyph(node)));
            }
        }
        if (cs == CardState::Active && !parts.meter.empty())
            if (const auto level = levelOf(node.plugin))
                paintMeter(g, parts.meter, *level);
        return;
    }

    // Nodos que no son plugin: símbolo y tipo en la banda; nombre y detalle debajo.
    const bool accent = node.accentArgb != 0;
    drawIcon(g, nodeVisual(node.kind).icon, toFloat(parts.identity), accent ? col(node.accentArgb) : col(tk.fg2));
    g.setFont(fonts.font(TypeRole::Label, density()));
    g.setColour(col(tk.fg3));
    g.drawText(console::headerText(fromStd(kindText(node.kind))), rectOf(parts.kind), juce::Justification::centredLeft,
               true);
    if (!box.gainCell.empty() && gainLine_)
    {
        // WS-214: la ganancia de entrada, de sólo lectura: bajo el selector si cabe, si no a la derecha de la banda
        g.setFont(fonts.consoleFont(ConsoleRole::Stat, density()));
        g.setColour(col(tk.fg));
        g.drawText(fromStd(formatStageGainUnit(gainLineDb_)), rectOf(box.gainCell), juce::Justification::centredRight,
                   true);
    }
    if (!box.patchCell.empty())
        return; // WS-163 (a): bajo la banda, el selector «Ent 2 ▾» (un componente hijo) ocupa el nodo
    if (!box.routeCell.empty())
    {
        // WS-214: bajo la banda, el selector de la salida (un componente hijo); con ramas en paralelo, su línea de
        // estado («2 ramas · PDC ...») debajo
        const int statusBottom = box.rect.bottom();
        if (const auto latency = outputLatencyCaption(state_); !latency.empty() && !box.captionCell.empty())
        {
            // WS-228: la latencia del canal en la cabecera, a la derecha del rótulo, en mono y color principal
            g.setFont(fonts.consoleFont(ConsoleRole::Stat, density()));
            g.setColour(col(tk.fg));
            g.drawText(fromStd(latency), rectOf(box.captionCell), juce::Justification::centredRight, true);
        }
        return;
    }
    g.setColour(col(tk.fg));
    g.setFont(nameFont);
    g.drawText(fromStd(node.label), rectOf(parts.title), juce::Justification::centredLeft, true);
    const auto meta = metaWithoutKind(nodeMetaText(state_, node), kindText(node.kind));
    if (!meta.empty())
    {
        g.setFont(metaFont);
        g.setColour(col(tk.fg2));
        g.drawText(fromStd(meta), rectOf(parts.meta), juce::Justification::centredLeft, true);
    }
    if (!status.text.empty())
    {
        g.setFont(captionFont);
        g.setColour(statusColour);
        g.drawText(fromStd(status.text), rectOf(parts.status), juce::Justification::centredLeft, true);
    }
}

void ChainCanvas::paintBigIdentity(juce::Graphics& g, const ChainNodeView& node, const IRect& area,
                                   CardState state) const
{
    // WS-210: caja de identidad del módulo alto. Con imagen del editor en la caché, la captura encajada sin deformar
    // (centrada, fondo `surface`, borde `line`, esquinas del tema); sin ella, el dibujo de trazo de la familia a este
    // tamaño con las iniciales. Un módulo que no está activo (bypass, cargando, inactivo, falta) se ve atenuado.
    const auto tk = tokensFor(theme().mode());
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const juce::Rectangle<int> r(area.x, area.y, area.w, area.h);
    const float radius = static_cast<float>(radius_);
    const bool dim = state != CardState::Active;
    const auto initials = fromStd(nodeGlyph(node));

    g.setColour(col(tk.surface));
    g.fillRoundedRectangle(r.toFloat(), radius);
    const auto it = thumbs_.find(node.plugin.value);
    if (it != thumbs_.end() && it->second.isValid())
    {
        juce::Graphics::ScopedSaveState saved(g);
        juce::Path clip;
        clip.addRoundedRectangle(r.toFloat(), radius);
        g.reduceClipRegion(clip);
        g.setOpacity(dim ? 0.45f : 1.0f);
        g.drawImage(it->second, r.reduced(1).toFloat(), juce::RectanglePlacement::centred);
    }
    else
    {
        const bool plain = state == CardState::Active || state == CardState::Bypass;
        const auto sketch = plain ? moduleSketchFor(node.family, node.label) : ModuleSketch::Plate;
        const std::uint32_t border = theme().finish().controlBorderStrong ? tk.lineStrong : tk.line;
        if (sketch == ModuleSketch::Plate)
        {
            g.setColour(col(tk.surface3));
            g.fillRoundedRectangle(r.reduced(1).toFloat(), radius);
            g.setColour(col(dim ? tk.fg3 : tk.fg2));
            g.setFont(FontRegistry::instance().fontForEm(
                std::clamp(static_cast<float>(r.getHeight()) * 0.38f, 14.0f, 40.0f), true, false));
            g.drawText(initials, r, juce::Justification::centred, false);
        }
        else
        {
            // El dibujo mide 100 x 50: se encaja sin deformar, centrado, con un margen.
            const auto inner = r.reduced(std::max(4, r.getHeight() / 12));
            const int w = std::max(std::min(inner.getWidth(), inner.getHeight() * 2), 2);
            const juce::Rectangle<int> drawing(inner.getCentreX() - w / 2, inner.getCentreY() - w / 4, w, w / 2);
            paintModuleSketch(g, drawing, sketch, tk, border, dim, initials);
            g.setColour(col(tk.fg3));
            g.setFont(FontRegistry::instance().consoleFont(ConsoleRole::Caption, density()));
            g.drawText(initials, r.reduced(5), juce::Justification::bottomLeft, false);
        }
    }
    const std::uint32_t edge = theme().finish().controlBorderStrong ? tk.lineStrong : tk.line;
    g.setColour(col(edge));
    g.drawRoundedRectangle(r.toFloat().reduced(0.5f), radius, 1.0f);
}

void ChainCanvas::paintPorts(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const
{
    const auto& t = theme();
    const auto tk = tokensFor(t.mode());
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const bool drafting = draftSource_.value != 0;
    const float pr = static_cast<float>(portRadius(density()));
    // WS-080: con una salida armada, la zona de agarre de cada destino válido se ve como un recuadro tenue (el dibujo
    // del puerto es pequeño; el objetivo táctil, grande) y los puertos que no sirven se atenúan.
    const auto zoneHint = [&](const IRect& z)
    {
        if (z.empty())
            return;
        g.setColour(col(tk.accent).withAlpha(0.14f));
        g.fillRect(toFloat(z).reduced(2.0f));
    };
    enum class Use
    {
        Usable,
        Unusable,
        Key
    };
    // Puerto redondo (maqueta: 14 px, fondo negro y aro de 2 px). Armado: relleno `accent`; destino válido: aro
    // `accent` de 3 px alrededor; sin uso (salida de un envío, extremo decorativo): más pequeño y de aro fino. La key
    // lleva el color de su cable y un punto dentro, para no depender sólo del color.
    const auto dot = [&](IPoint p, Use use, bool highlight, bool dimmed, bool armed)
    {
        const auto c = toPoint(p);
        if (highlight)
        {
            g.setColour(col(tk.accent));
            g.drawEllipse(c.x - pr - 5.0f, c.y - pr - 5.0f, 2.0f * (pr + 5.0f), 2.0f * (pr + 5.0f), 3.0f);
        }
        const float r = use == Use::Unusable ? pr - 2.0f : pr;
        const auto ring = use == Use::Key ? t.stateFill(ControlState::Safe)
                                          : (use == Use::Unusable || dimmed ? col(tk.lineStrong) : col(tk.fg));
        g.setColour(armed ? col(tk.accent) : col(tk.bg));
        g.fillEllipse(c.x - r, c.y - r, 2.0f * r, 2.0f * r);
        g.setColour(armed || highlight ? col(tk.accent) : ring);
        g.drawEllipse(c.x - r + 1.0f, c.y - r + 1.0f, 2.0f * r - 2.0f, 2.0f * r - 2.0f,
                      use == Use::Unusable ? 1.5f : 2.0f);
        if (use == Use::Key)
        {
            g.setColour(highlight ? col(tk.accent) : ring);
            g.fillEllipse(c.x - 2.5f, c.y - 2.5f, 5.0f, 5.0f);
        }
    };

    // WS-163 (a): el fin de canal no tiene salida dibujada (nada sale de él en el lienzo de la Consola).
    const bool endOfChannel =
        node.kind == ChainNodeKind::Pre && std::none_of(state_.edges.begin(), state_.edges.end(),
                                                        [&node](const ChainEdgeView& e) { return e.from == node.id; });
    if (node.kind != ChainNodeKind::Output && !endOfChannel)
    {
        const bool source = drafting && draftSource_ == node.id;
        dot(box.outPoint, hasConnectableOutput(node.kind) ? Use::Usable : Use::Unusable, source, false, source);
    }
    if (!box.inMainZone.empty() || node.kind == ChainNodeKind::Trim || node.kind == ChainNodeKind::Output ||
        node.kind == ChainNodeKind::Send)
    {
        const bool target = drafting && canConnect(state_, draftSource_, node.id, InputPort::Main);
        if (target)
            zoneHint(box.inMainZone);
        const bool usable = !box.inMainZone.empty();
        dot(box.inMainPoint, usable ? Use::Usable : Use::Unusable, target, !usable || (drafting && !target), false);
        if (hasJoin(node) && node.kind != ChainNodeKind::Sum)
        {
            // WS-163 (a): a la entrada a la que llegan dos o más cables, un ⊕ sobre el puerto.
            const auto c = toPoint(box.inMainPoint);
            const float jr = pr + 3.0f;
            g.setColour(col(tk.bg));
            g.fillEllipse(c.x - jr, c.y - jr, 2.0f * jr, 2.0f * jr);
            g.setColour(target ? col(tk.accent) : col(tk.fg2));
            g.drawEllipse(c.x - jr, c.y - jr, 2.0f * jr, 2.0f * jr, 2.0f);
            g.setColour(col(tk.fg));
            g.drawLine(c.x - jr * 0.55f, c.y, c.x + jr * 0.55f, c.y, 2.0f);
            g.drawLine(c.x, c.y - jr * 0.55f, c.x, c.y + jr * 0.55f, 2.0f);
        }
    }
    if (!box.inKeyZone.empty())
    {
        const bool target = drafting && canConnect(state_, draftSource_, node.id, InputPort::Sidechain);
        if (target)
            zoneHint(box.inKeyZone);
        dot(box.inKeyPoint, Use::Key, target, drafting && !target, false);
    }
}

void ChainCanvas::paintJoin(juce::Graphics& g, const ChainNodeView& node, const ChainNodeBox& box) const
{
    // WS-163 (a): el rótulo del ⊕ («2 ramas · PDC +1,4 ms») encima del nodo, en el hueco entre filas.
    const auto caption = joinCaption(state_, node);
    const IRect r = joinLabelRect(state_, box, joinLabelHeight(density(), zoom_), zoom_ < 1.0);
    if (caption.empty() || r.empty())
        return;
    const auto tk = tokensFor(theme().mode());
    g.setFont(FontRegistry::instance().consoleFont(ConsoleRole::Caption, density()));
    g.setColour(juce::Colour(static_cast<juce::uint32>(node.id == selectedNode_ ? tk.accentText : tk.fg2)));
    g.drawText(fromStd(caption), juce::Rectangle<int>(r.x, r.y, r.w, r.h),
               node.kind == ChainNodeKind::Sum ? juce::Justification::centred : juce::Justification::centredLeft,
               false);
}

void ChainCanvas::paint(juce::Graphics& g)
{
    const auto tk = tokensFor(theme().mode());
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    const auto clip = g.getClipBounds();
    g.fillAll(col(tk.bg));
    if (!state_.valid)
    {
        g.setColour(col(tk.fg2));
        g.setFont(theme().uiFont(density()));
        g.drawFittedText(utf8("No hay canal que mostrar"), getLocalBounds(), juce::Justification::centred, 1);
        return;
    }
    // Rejilla de apoyo de 32 px (maqueta: líneas `surface` sobre `bg`), sólo la parte que se repinta.
    constexpr int kGrid = 32;
    g.setColour(col(tk.surface));
    for (int x = (clip.getX() / kGrid) * kGrid; x < clip.getRight(); x += kGrid)
        g.fillRect(x, clip.getY(), 1, clip.getHeight());
    for (int y = (clip.getY() / kGrid) * kGrid; y < clip.getBottom(); y += kGrid)
        g.fillRect(clip.getX(), y, clip.getWidth(), 1);

    const auto inClip = [&](const juce::Rectangle<int>& r) { return r.intersects(clip); };
    for (std::size_t i = 0; i < cables_.size(); ++i)
        if (static_cast<int>(i) != selectedEdge_ && cables_[i].valid && inClip(cables_[i].bounds))
            paintEdge(g, i, false);
    if (selectedEdge_ >= 0 && selectedEdge_ < static_cast<int>(cables_.size()) &&
        cables_[static_cast<std::size_t>(selectedEdge_)].valid)
        paintEdge(g, static_cast<std::size_t>(selectedEdge_), true);
    const int reach = metricsFor(density()).controlHeight; // los puertos sobresalen media zona del nodo
    for (const auto& node : state_.nodes)
        if (const auto* box = geometry_.find(node.id))
            if (inClip(juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h).expanded(reach)))
            {
                paintNode(g, node, *box);
                if (zoom_ >= 1.0) // vista general: los puertos no se ofrecen (ver hitAt), tampoco se dibujan
                {
                    paintPorts(g, node, *box);
                    paintJoin(g, node, *box);
                    // WS-166 (b): «→ Reverb» bajo el nodo del que sale un envío con toma intermedia.
                    if (const auto m = tapMarkerRectOf(node.id); !m.empty())
                    {
                        const auto it = std::find_if(tapMarkers_.begin(), tapMarkers_.end(),
                                                     [&node](const TapMarkerSpec& t) { return t.node == node.id; });
                        g.setFont(FontRegistry::instance().consoleFont(ConsoleRole::Caption, density()));
                        g.setColour(col(tk.accentText));
                        g.drawText(fromStd(it->text), juce::Rectangle<int>(m.x, m.y, m.w, m.h),
                                   juce::Justification::centredLeft, true);
                    }
                }
            }
    if (emptyHint_.isNotEmpty()) // WS-124: estado vacío, bajo los nodos
    {
        const auto rect = emptyHintRect();
        juce::AttributedString text;
        text.setJustification(juce::Justification::centred);
        text.append(emptyHint_, theme().uiFont(density()), col(tk.fg2));
        juce::TextLayout layout;
        layout.createLayout(text, static_cast<float>(rect.getWidth()));
        layout.draw(g, rect.toFloat());
    }
    for (std::size_t i = 0; i < cables_.size(); ++i)
        if (static_cast<int>(i) != selectedEdge_ && cables_[i].valid && inClip(cables_[i].labelRect))
            paintEdgeLabel(g, i, false);
    if (selectedEdge_ >= 0 && selectedEdge_ < static_cast<int>(cables_.size()))
        paintEdgeLabel(g, static_cast<std::size_t>(selectedEdge_), true);
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainSidePanel
// ---------------------------------------------------------------------------------------------------------------------
ChainSidePanel::ChainSidePanel()
{
    help::set(*this, "chain.inspector");
    setTitle(utf8("Panel de la selecci\xc3\xb3n"));
}

void ChainSidePanel::clear()
{
    items_.clear();
    removeAllChildren();
    retireButtons(buttons_);
}

void ChainSidePanel::addLine(const juce::String& text, bool bold, bool mono, int maxLines)
{
    Item item;
    item.text = text;
    item.bold = bold;
    item.mono = mono;
    item.maxLines = std::max(maxLines, 1);
    items_.push_back(std::move(item));
}

WsButton& ChainSidePanel::addButtons(const std::vector<std::pair<juce::String, std::function<void()>>>& defs)
{
    Item item;
    for (const auto& [text, fn] : defs)
    {
        auto b = std::make_unique<WsButton>(text);
        b->setStyle(theme(), density());
        b->onClick = fn;
        addAndMakeVisible(*b);
        item.buttons.push_back(static_cast<int>(buttons_.size()));
        buttons_.push_back(std::move(b));
    }
    const int first = item.buttons.front();
    items_.push_back(std::move(item));
    resized();
    return *buttons_[static_cast<std::size_t>(first)];
}

int ChainSidePanel::itemHeight(const Item& item) const
{
    const auto m = metricsFor(density());
    if (!item.buttons.empty())
        return m.controlHeight;
    return item.maxLines * (m.fontHeight + 6) + 4;
}

int ChainSidePanel::idealHeight() const
{
    const auto m = metricsFor(density());
    int h = 2 * m.margin;
    for (const auto& item : items_)
        h += itemHeight(item) + m.gap;
    return h;
}

std::vector<juce::String> ChainSidePanel::lineTexts() const
{
    std::vector<juce::String> v;
    for (const auto& item : items_)
        if (item.buttons.empty())
            v.push_back(item.text);
    return v;
}

void ChainSidePanel::styleChanged()
{
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    resized();
}

void ChainSidePanel::resized()
{
    const auto m = metricsFor(density());
    int y = m.margin;
    const int x = m.margin;
    const int w = getWidth() - 2 * m.margin;
    for (const auto& item : items_)
    {
        const int h = itemHeight(item);
        if (!item.buttons.empty())
        {
            const int n = static_cast<int>(item.buttons.size());
            const int bw = (w - (n - 1) * m.gap) / n;
            for (int i = 0; i < n; ++i)
                buttons_[static_cast<std::size_t>(item.buttons[static_cast<std::size_t>(i)])]->setBounds(
                    x + i * (bw + m.gap), y, bw, h);
        }
        y += h + m.gap;
    }
}

/// WS-142: «Rótulo: valor (aclaración)». El rótulo y la aclaración en la fuente de interfaz; la monoespaciada sólo en
/// el valor numérico. Sin «: » todo va en la fuente de interfaz. Es el único sitio de la Cadena que pide `monoFont`
/// para texto corrido (inspector y línea de estado).
void appendLabelValue(juce::AttributedString& out, const juce::String& text, const Theme& t, Density d,
                      juce::Colour labelColour, juce::Colour valueColour, bool capsLabel = false)
{
    out.setJustification(juce::Justification::topLeft);
    const auto colon = text.indexOf(": ");
    if (colon < 0)
    {
        out.append(text, t.uiFont(d, false), labelColour);
        return;
    }
    if (capsLabel) // WS-180 (d): el rótulo en mayúsculas espaciadas (maqueta: «LATENCIA CANAL 1,7 ms»)
        out.append(console::headerText(text.substring(0, colon)) + " ",
                   FontRegistry::instance().font(TypeRole::Label, d), labelColour);
    else
        out.append(text.substring(0, colon + 2), t.uiFont(d, false), labelColour);
    const auto value = text.substring(colon + 2);
    const auto note = value.indexOf(" ("); // «(estimada)», «(motor)»: aclaración
    out.append(note > 0 ? value.substring(0, note) : value, t.monoFont(d), valueColour);
    if (note > 0)
        out.append(value.substring(note), t.uiFont(d, false), labelColour);
}

void ChainSidePanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto m = metricsFor(density());
    const float radius = themedRadius(theme(), density());
    g.setColour(t.surface());
    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), radius);
    g.setColour(t.outline());
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), radius, 1.0f);

    int y = m.margin;
    for (const auto& item : items_)
    {
        const int h = itemHeight(item);
        if (item.buttons.empty())
        {
            const auto colour = item.bold ? t.textPrimary() : t.textSecondary();
            const juce::Rectangle<int> box(m.margin, y, getWidth() - 2 * m.margin, h);
            if (item.mono && item.text.contains(": "))
            {
                juce::AttributedString text;
                appendLabelValue(text, item.text, t, density(), colour, t.textPrimary());
                text.draw(g, box.toFloat());
                y += h + m.gap;
                continue;
            }
            g.setColour(colour);
            g.setFont(t.uiFont(density(), item.bold));
            // WS-124: las líneas de varias filas se parten en filas (escala 1,0); con la escala por defecto JUCE las
            // aprieta en una sola fila hasta 0,7 de ancho y se leen mal.
            g.drawFittedText(item.text, box, juce::Justification::topLeft, item.maxLines,
                             item.maxLines > 1 ? 1.0f : 0.0f);
        }
        y += h + m.gap;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainChoicePanel
// ---------------------------------------------------------------------------------------------------------------------
ChainChoicePanel::ChainChoicePanel()
{
    setTitle(utf8("Opciones"));
    setWantsKeyboardFocus(true);
    addAndMakeVisible(viewport_);
    viewport_.setViewedComponent(&rows_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(cancel_);
    help::set(cancel_, "chain.choice-cancel");
    cancel_.onClick = [this]
    {
        if (onCancel)
            onCancel();
    };
}

void ChainChoicePanel::styleChanged()
{
    cancel_.setStyle(theme(), density());
    for (auto& b : buttons_)
        b->setStyle(theme(), density());
    resized();
}

juce::TextLayout ChainChoicePanel::messageLayout(int width) const
{
    juce::AttributedString text;
    text.setJustification(juce::Justification::topLeft);
    text.append(message_, theme().uiFont(density()), theme().textSecondary());
    juce::TextLayout layout;
    layout.createLayout(text, static_cast<float>(std::max(width, 1)));
    return layout;
}

void ChainChoicePanel::setContent(const juce::String& title, std::vector<ChoiceEntry> entries, juce::Point<int> anchor,
                                  const juce::String& message)
{
    message_ = message;
    title_ = title;
    entries_ = std::move(entries);
    anchor_ = anchor;
    rebuild();
    resized();
    // WS-204: la opción vigente (p. ej. el origen de la key) queda a la vista aunque esté más allá de la novena fila.
    viewport_.setViewPosition(0, 0);
    for (std::size_t i = 0; i < entries_.size() && i < buttons_.size(); ++i)
        if (entries_[i].current && buttons_[i] != nullptr)
        {
            viewport_.setViewPosition(0, std::max(0, buttons_[i]->getY() - metricsFor(density()).controlHeight));
            break;
        }
    repaint();
}

void ChainChoicePanel::rebuild()
{
    rows_.removeAllChildren();
    retireButtons(buttons_);
    for (const auto& e : entries_)
    {
        if (e.separator)
        {
            buttons_.push_back(nullptr);
            continue;
        }
        auto b = std::make_unique<WsButton>(fromStd(e.text));
        b->setStyle(theme(), density());
        b->setAlpha(e.dimmed ? 0.55f : 1.0f);
        // WS-166 (b), QA N5/C2: la acción principal del aviso de latencia («Cambiar») y la toma vigente se resaltan con
        // el mismo estilo de selección que usa el resto de la app; «No cambiar» queda como secundaria.
        if (e.id == "route-latency-apply" || (e.current && e.id.rfind("tap:", 0) == 0))
            b->setSelected(true);
        // WS-203: las dos entradas que colocan un plugin nuevo explican qué hacen (WS-194); el resto, la ayuda
        // genérica.
        const bool keyOption = e.id.rfind("key:", 0) == 0; // WS-204: las opciones de «Key desde…»
        if (keyOption)
            help::set(*b, e.dimmed ? "chain.key-option-off" : "chain.key-option");
        else if (e.id.rfind("tap:", 0) == 0) // WS-166 (b): las tomas del envío
            help::set(*b, e.dimmed ? "chain.choice-option-off" : "chain.tap-option");
        else if (e.id.rfind("group:", 0) == 0) // WS-166 (a): los grupos de «Va a»
            help::set(*b, e.dimmed ? "chain.route-group-off"
                                   : (e.id == "group:new" ? "chain.route-new-group" : "chain.route-group"));
        else if (e.dimmed)
            help::set(*b, "chain.choice-option-off");
        else if (e.id == "parallel-with")
            help::set(*b, "chain.node-parallel");
        else if (e.id == "plugin-after")
            help::set(*b, "chain.node-after");
        else
            help::set(*b, "chain.choice-option");
        b->onClick = [this, id = e.id]
        {
            if (onChoose)
                onChoose(id);
        };
        rows_.addAndMakeVisible(*b);
        buttons_.push_back(std::move(b));
    }
}

void ChainChoicePanel::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int boxW = std::min(getWidth() - 2 * m.margin, ctl * 13 / 2 + m.margin);
    int rowsH = 0;
    for (const auto& e : entries_)
        rowsH += e.separator ? m.gap : ctl + m.gap;
    const int innerPad = m.margin / 2 + 2;
    int messageH = 0;
    if (message_.isNotEmpty())
        messageH = static_cast<int>(std::ceil(messageLayout(boxW - 2 * innerPad).getHeight())) + m.gap;
    const int chrome = ctl + 3 * m.gap + ctl + m.margin + messageH; // título + huecos + Cancelar + margen + mensaje
    const int maxH = std::max(getHeight() - 2 * m.margin, 3 * ctl);
    const int boxH = std::min(rowsH + chrome, maxH);
    int x = std::clamp(anchor_.x, m.margin, std::max(m.margin, getWidth() - boxW - m.margin));
    int y = std::clamp(anchor_.y, m.margin, std::max(m.margin, getHeight() - boxH - m.margin));
    box_ = {x, y, boxW, boxH};

    auto area = box_.reduced(m.margin / 2 + 2);
    titleArea_ = area.removeFromTop(ctl);
    area.removeFromTop(m.gap);
    messageArea_ = area.removeFromTop(messageH > 0 ? messageH - m.gap : 0);
    if (messageH > 0)
        area.removeFromTop(m.gap);
    cancel_.setBounds(area.removeFromBottom(ctl));
    area.removeFromBottom(m.gap);
    viewport_.setBounds(area);

    const int innerW = area.getWidth() - viewport_.getScrollBarThickness();
    int ry = 0;
    for (std::size_t i = 0; i < entries_.size(); ++i)
    {
        if (entries_[i].separator)
        {
            ry += m.gap;
            continue;
        }
        buttons_[i]->setBounds(0, ry, std::max(innerW, ctl), ctl);
        ry += ctl + m.gap;
    }
    rows_.setSize(std::max(innerW, ctl), std::max(ry, area.getHeight()));
}

void ChainChoicePanel::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background().withAlpha(0.62f));
    const float radius = themedRadius(theme(), density());
    g.setColour(t.surface());
    g.fillRoundedRectangle(box_.toFloat(), radius);
    g.setColour(t.selection());
    g.drawRoundedRectangle(box_.toFloat(), radius, 2.0f);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(title_, titleArea_, juce::Justification::centredLeft, 1);
    if (message_.isNotEmpty() && !messageArea_.isEmpty())
        messageLayout(messageArea_.getWidth()).draw(g, messageArea_.toFloat());
}

void ChainChoicePanel::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()) && onCancel)
        onCancel();
}

bool ChainChoicePanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onCancel)
            onCancel();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainHelpSheet (WS-124)
// ---------------------------------------------------------------------------------------------------------------------
ChainHelpSheet::ChainHelpSheet()
{
    setTitle(utf8("Tipos de nodo de la cadena"));
    setWantsKeyboardFocus(true);
    addAndMakeVisible(viewport_);
    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addAndMakeVisible(close_);
    help::set(close_, "chain.help-close");
    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
}

void ChainHelpSheet::styleChanged()
{
    close_.setStyle(theme(), density());
    resized();
}

void ChainHelpSheet::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int boxW = std::min(getWidth() - 2 * m.margin, 48 * m.fontHeight);
    const int boxH = std::max(getHeight() - 2 * m.margin, 4 * ctl);
    box_ = juce::Rectangle<int>(boxW, boxH).withCentre(getLocalBounds().getCentre());
    auto area = box_.reduced(m.margin / 2 + 2);
    titleArea_ = area.removeFromTop(ctl);
    area.removeFromTop(m.gap);
    close_.setBounds(area.removeFromBottom(ctl));
    area.removeFromBottom(m.gap);
    manualArea_ = area.removeFromBottom(2 * m.fontHeight + 4);
    area.removeFromBottom(m.gap);
    viewport_.setScrollBarThickness(density() == Density::Touch ? 20 : 14);
    viewport_.setBounds(area);
    const int w = std::max(viewport_.getMaximumVisibleWidth(), ctl);
    content_.setSize(w, std::max(content_.layout(w, nullptr), viewport_.getMaximumVisibleHeight()));
}

int ChainHelpSheet::Content::layout(int width, juce::Graphics* g) const
{
    const auto& t = owner_.theme();
    const auto d = owner_.density();
    const auto m = metricsFor(d);
    const int pad = m.gap;
    const int inner = std::max(width - 2 * pad, 1);
    const float textW = static_cast<float>(std::max(inner - 2 * pad, 1));
    const auto textBlock = [&](const juce::String& text, const juce::Font& font, juce::Colour colour, int y)
    {
        juce::AttributedString a;
        a.setJustification(juce::Justification::topLeft);
        a.append(text, font, colour);
        juce::TextLayout layout;
        layout.createLayout(a, textW);
        const int h = static_cast<int>(std::ceil(layout.getHeight()));
        if (g != nullptr)
            layout.draw(*g, juce::Rectangle<float>(static_cast<float>(2 * pad), static_cast<float>(y), textW,
                                                   static_cast<float>(h)));
        return h;
    };
    int y = pad;
    for (const auto& entry : allNodeHelp())
    {
        const int top = y;
        y += pad;
        y += textBlock(fromStd(entry.title), t.uiFont(d, true), t.selection(), y) + m.gap / 2;
        y += textBlock(fromStd(entry.shortText), t.uiFont(d, true), t.textPrimary(), y) + m.gap / 2;
        y += textBlock(fromStd(entry.longText), t.uiFont(d), t.textSecondary(), y) + m.gap;
        // Mini-diagrama: una a tres líneas en fuente mono sobre un fondo propio.
        const int lines = 1 + static_cast<int>(std::count(entry.diagram.begin(), entry.diagram.end(), '\n'));
        const int diagramH = lines * m.fontHeight + m.gap;
        if (g != nullptr)
        {
            g->setColour(t.background());
            g->fillRoundedRectangle(juce::Rectangle<float>(static_cast<float>(2 * pad), static_cast<float>(y), textW,
                                                           static_cast<float>(diagramH)),
                                    4.0f);
            g->setColour(t.textPrimary());
            g->setFont(t.monoFont(d));
            g->drawFittedText(fromStd(entry.diagram),
                              juce::Rectangle<int>(2 * pad + m.gap, y + m.gap / 2, static_cast<int>(textW) - 2 * m.gap,
                                                   diagramH - m.gap),
                              juce::Justification::topLeft, lines);
        }
        y += diagramH + pad;
        if (g != nullptr)
        {
            g->setColour(t.outline());
            g->drawRoundedRectangle(juce::Rectangle<float>(static_cast<float>(pad), static_cast<float>(top),
                                                           static_cast<float>(inner), static_cast<float>(y - top)),
                                    themedRadius(t, d), 1.0f);
        }
        y += pad;
    }
    return y;
}

void ChainHelpSheet::Content::paint(juce::Graphics& g)
{
    layout(getWidth(), &g);
}

void ChainHelpSheet::paint(juce::Graphics& g)
{
    const auto& t = theme();
    g.fillAll(t.background().withAlpha(0.62f));
    const float radius = themedRadius(theme(), density());
    g.setColour(t.surface());
    g.fillRoundedRectangle(box_.toFloat(), radius);
    g.setColour(t.selection());
    g.drawRoundedRectangle(box_.toFloat(), radius, 2.0f);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(fromStd(helpSheetTitle()), titleArea_, juce::Justification::centredLeft, 1);
    g.setColour(t.textSecondary());
    g.setFont(t.uiFont(density()));
    g.drawFittedText(fromStd(helpManualText()), manualArea_, juce::Justification::centredLeft, 2);
}

void ChainHelpSheet::mouseUp(const juce::MouseEvent& e)
{
    if (!box_.contains(e.getPosition()) && onClose)
        onClose();
}

bool ChainHelpSheet::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose)
            onClose();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// ChainView
// ---------------------------------------------------------------------------------------------------------------------
ChainView::ChainView(IRackSource& source) : source_(source)
{
    setTitle(utf8("Cadena"));
    setWantsKeyboardFocus(true);

    for (auto* b : {&close_, &prev_, &next_, &toLinear_, &zoomOut_, &zoomIn_, &thumbs_, &addPlugin_, &fit_,
                    &removeChannel_, &help_})
        addAndMakeVisible(*b);
    // WS-142: el mismo lenguaje que la fila del panel de plugin: IconButton con icono y rótulo, chevrones ‹ ›.
    close_.setIcon(
        Icon::Back); // WS-142: ya no se ve en la banda (la franja de modos navega); sigue como API y accesible
    close_.setVisible(false);
    prev_.setIcon(Icon::ChevronLeft);
    next_.setIcon(Icon::ChevronRight);
    toLinear_.setIcon(Icon::Undo);
    toLinear_.setText(utf8("Volver a cadena"));
    toLinear_.setVisible(false); // sólo en modo foco (canal que puede volver a lineal)
    toLinear_.setAccessibleName(utf8("Volver a la cadena lineal"));
    zoomOut_.setIcon(Icon::Minus);
    zoomIn_.setIcon(Icon::Add);
    // WS-210: «Miniaturas», junto al zoom. Conmutado (relleno `accent` encendido; el lector de pantalla lo anuncia como
    // pulsado). Empieza apagado; el Rack le pasa lo guardado en `ui-prefs.json`.
    thumbs_.setIcon(Icon::Editor);
    thumbs_.setText(utf8("Miniaturas"));
    thumbs_.setToggleable(true);
    addPlugin_.setIcon(Icon::Plugins);
    addPlugin_.setText(utf8("Plugin"));
    fit_.setIcon(Icon::Move); // sólo icono: «Ajustar a pantalla» va como nombre accesible
    help_.setIcon(Icon::Info);
    removeChannel_.setIcon(Icon::Remove);
    // WS-142 (decisión del proyecto): sólo icono, título accesible «Quitar canal/bus» (lo fija refresh()).
    removeChannel_.setAccessibleName(removeLabel_);
    close_.setAccessibleName(utf8("Volver al Rack"));
    prev_.setAccessibleName(utf8("Canal anterior"));
    next_.setAccessibleName(utf8("Canal siguiente"));
    zoomOut_.setAccessibleName(utf8("Reducir zoom"));
    zoomIn_.setAccessibleName(utf8("Aumentar zoom"));
    thumbs_.setAccessibleName(utf8("Miniaturas de los plugins"));
    thumbs_.setTitle(utf8("Miniaturas de los plugins"));
    fit_.setAccessibleName(utf8("Ajustar la cadena a la pantalla"));
    help_.setAccessibleName(utf8("Qu\xc3\xa9 es cada nodo: ayuda de la cadena"));
    help_.setTitle(utf8("Qu\xc3\xa9 es cada nodo: ayuda de la cadena"));
    close_.setTitle(utf8("Volver al Rack"));
    prev_.setTitle(utf8("Canal anterior"));
    next_.setTitle(utf8("Canal siguiente"));
    zoomOut_.setTitle(utf8("Reducir zoom"));
    zoomIn_.setTitle(utf8("Aumentar zoom"));
    fit_.setTitle(utf8("Ajustar la cadena a la pantalla"));
    help::set(prev_, "chain.prev");
    help::set(next_, "chain.next");
    help::set(toLinear_, "chain.to-linear");
    help::set(zoomOut_, "chain.zoom-out");
    help::set(zoomIn_, "chain.zoom-in");
    help::set(thumbs_, "chain.thumbs");
    help::set(fit_, "chain.fit");
    help::set(help_, "chain.help");
    help::set(removeChannel_, "chain.remove-channel");
    help::set(addPlugin_, "chain.add-plugin");
    help::set(close_, "chain.back");

    addAndMakeVisible(viewport_);
    viewport_.setViewedComponent(&canvas_, false);
    viewport_.onScrolled = [this] { syncThumbnails(); }; // WS-210: sólo se piden las miniaturas de lo que se ve
    viewport_.setScrollBarsShown(true, true);
    viewport_.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::nonHover);
    addChildComponent(side_);
    addChildComponent(column_);
    addChildComponent(overlay_);
    addChildComponent(levelEntry_);
    addChildComponent(receives_);
    addChildComponent(helpSheet_);

    help_.onClick = [this] { openHelpSheet(); };
    helpSheet_.onClose = [this] { closeHelpSheet(); };
    canvas_.helpAvoid = [this]
    { return side_.isVisible() ? canvas_.getLocalArea(this, side_.getBounds()) : juce::Rectangle<int>(); };
    canvas_.onLongPress = [this](const Hit& hit)
    {
        if (hit.kind == HitKind::Edge)
            showEdgeHelp(hit.edge);
        else
            showNodeHelp(hit.node);
        return bubbleVisible_;
    };
    close_.onClick = [this]
    {
        if (onClose)
            onClose();
    };
    prev_.onClick = [this] { stepChannel(-1); };
    next_.onClick = [this] { stepChannel(+1); };
    toLinear_.onClick = [this] { returnToLinear(); };
    zoomOut_.onClick = [this]
    {
        if (overviewZoom_ <= 0.0)
            setZoomLevel(zoomLevel_ - 1);
    };
    zoomIn_.onClick = [this] { setZoomLevel(overviewZoom_ > 0.0 ? 0 : zoomLevel_ + 1); };
    fit_.onClick = [this] { fitToScreen(); };
    thumbs_.onClick = [this] { setChainThumbnails(!chainThumbs_, true); };
    removeChannel_.onClick = [this] { requestRemoveChannel(); };
    addPlugin_.onClick = [this] { addPluginNode(); };
    wireColumn();
    canvas_.onHit = [this](const Hit& hit) { onCanvasTap(hit); };
    canvas_.onEye = [this](PluginId plugin)
    {
        dismissHelpBubble();
        // WS-180 (d): con una conexion armada el ojo no actua: el toque hace lo que hacia el cuerpo del nodo.
        if (cellTapAsBody(makeNodeId(NodeSpace::Plugin, plugin.value)))
            return;
        if (onToggleEye)
            onToggleEye(plugin); // WS-155: no cambia la selección, el borrador ni el zoom
    };
    canvas_.editorLookup = [this](const ChainNodeView& node) -> EditorKnowledge
    {
        // WS-155: una consulta por plugin (el detalle copia sus parámetros); se vuelve a preguntar si cambia el plugin.
        // Estado del slot del Rack (fallido, cargando o inactivo): el mismo `cardStateOf` que atenúa la tarjeta.
        for (const auto& channel : source_.state().channels)
            for (const auto& slot : channel.slots)
                if (slot.id == node.plugin)
                {
                    const auto state = cardStateOf(slot, false);
                    if (state == CardState::Failed || state == CardState::Loading || state == CardState::Inactive)
                        return {false, true, true};
                }
        const std::string key = node.label + "|" + node.format;
        const auto it = editorCache_.find(node.plugin.value);
        if (it != editorCache_.end() && it->second.first == key)
            return {true, it->second.second};
        const auto detail = source_.pluginDetail(node.plugin);
        if (!detail.known)
            return {};
        editorCache_[node.plugin.value] = {key, detail.hasEditor};
        return {true, detail.hasEditor};
    };
    canvas_.onBypass = [this](PluginId plugin)
    {
        dismissHelpBubble();
        const auto node = makeNodeId(NodeSpace::Plugin, plugin.value);
        if (cellTapAsBody(node)) // con una conexion armada la celda no actua: conecta o cancela como el cuerpo
            return;
        toggleBypass(node); // WS-180 (d): la celda del bypass del nodo
    };
    canvas_.onKeyCell = [this](PluginId plugin)
    {
        dismissHelpBubble();
        const auto node = makeNodeId(NodeSpace::Plugin, plugin.value);
        if (draft_.active())
            tapInPort(node, InputPort::Sidechain); // con una conexión armada conecta a la key, como el puerto
        else
            tapKeyCell(node); // WS-204
    };
    canvas_.onPatchCell = [this]
    {
        dismissHelpBubble();
        tapPatchCell(); // WS-163 (a)
    };
    canvas_.onRouteCell = [this]
    {
        dismissHelpBubble();
        // Con una conexión armada el selector no actúa: conecta o cancela como el cuerpo del nodo (como las demás
        // celdas)
        for (const auto& n : state_.nodes)
            if (n.kind == ChainNodeKind::Pre && cellTapAsBody(n.id))
                return;
        openRoutePicker(); // WS-214: el mismo «Va a» que la celda de la columna derecha
    };
    canvas_.stateLookup = [this](const ChainNodeView& node) -> CardState
    {
        // WS-180 (d): el estado del módulo (cargando, fallido, inactivo) es el del slot del Rack: el mismo
        // `cardStateOf`.
        for (const auto& channel : source_.state().channels)
            for (const auto& slot : channel.slots)
                if (slot.id == node.plugin)
                    return cardStateOf(slot, false);
        return CardState::Active;
    };
    canvas_.onMagnify = [this](float factor) { pinch(static_cast<double>(factor)); };
    overlay_.onChoose = [this](const std::string& id)
    {
        if (!overlayPick_)
            return;
        const auto pick = overlayPick_; // la acción cierra el panel y con él destruiría su propia función
        pick(id);
    };
    overlay_.onCancel = [this] { closeOverlay(); };

    zoomText_ = zoomLabel(kZoomLevels[0]);
    const auto& st = source_.state();
    if (!st.channels.empty())
        channel_ = st.channels.front().id;
    refresh();
}

ChainView::~ChainView()
{
    stopTimer();
    viewport_.onScrolled = nullptr;
    viewport_.setViewedComponent(nullptr, false);
}

void ChainView::visibilityChanged()
{
    // Los medidores por nodo se leen a 30 Hz sólo con la vista a la vista.
    if (isVisible())
    {
        if (!isTimerRunning())
            startTimer(1000 / timing::meterHz);
        syncThumbnails(); // WS-210: las miniaturas sólo se piden con la Cadena a la vista
    }
    else
    {
        stopTimer();
    }
}

void ChainView::timerCallback()
{
    if (bubbleVisible_ && juce::Time::getMillisecondCounter() - bubbleSince_ > static_cast<juce::uint32>(kHelpBubbleMs))
        dismissHelpBubble();
    pollMeters();
    column_.expirePending(); // una creación que el motor no confirmó (rechazada o perdida) deja la fila en −∞
    receives_.expirePending();
    if (++meterTicks_ % timing::meterHz == 0) // una vez por segundo: miniaturas que hayan llegado
        syncThumbnails();
}

int ChainView::pollMeters()
{
    int changed = 0;
    for (const auto& node : state_.nodes)
        if (node.kind == ChainNodeKind::Plugin)
            if (canvas_.setLevel(node.plugin, source_.pluginMeter(node.plugin)))
                ++changed;
    return changed;
}

void ChainView::setFloating(const FloatingSet* floating)
{
    canvas_.setFloating(floating); // WS-155: sólo repone los ojos; no repinta el lienzo entero
}

void ChainView::setShowThumbnails(bool show)
{
    if (show == showThumbnails_)
        return;
    showThumbnails_ = show;
    syncThumbnails();
}

void ChainView::setChainThumbnails(bool on, bool notify)
{
    thumbs_.setToggled(on);
    if (on != chainThumbs_)
    {
        chainThumbs_ = on;
        canvas_.setTallModules(on);
        // Relee el estado (las revisiones de las capturas pueden haber cambiado mientras estaba apagado), reparte el
        // lienzo, que cambia de alto, y pide lo que se ve.
        refresh();
    }
    if (notify && onThumbsToggled)
        onThumbsToggled(on);
}

void ChainView::syncThumbnails()
{
    if (!state_.valid || syncingThumbs_ || !isVisible())
        return; // oculta no se pide ni se vacía nada: al volver a verse (`visibilityChanged`) se repone
    // WS-210: la imagen del editor sólo se pinta (y sólo se pide) con el botón «Miniaturas» encendido, la preferencia
    // de Ajustes en Sí, la Cadena a la vista y a 100 % o más (la vista general no lleva miniaturas). Apagado: no se
    // pide nada y el lienzo se vacía.
    const bool wanted = chainThumbs_ && showThumbnails_ && overviewZoom_ <= 0.0;
    // Copia de lo que hace falta: pedir una miniatura puede avisar de forma síncrona (mock) y volver a entrar por
    // refresh(), que reemplaza `state_` mientras se recorre.
    struct Wanted
    {
        PluginId plugin;
        std::uint64_t revision = 0;
        int width = 0;
        bool onScreen = false;
    };
    std::vector<Wanted> plugins;
    const auto view = viewport_.getViewArea();
    for (const auto& node : state_.nodes)
        if (node.kind == ChainNodeKind::Plugin)
        {
            Wanted w;
            w.plugin = node.plugin;
            w.revision = node.thumbnailRevision;
            if (const auto* box = canvas_.geometry().find(node.id); box != nullptr && box->tall)
            {
                w.onScreen = view.intersects(juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h));
                // Ancho pintado de la caja de identidad: el motor entrega como mucho este ancho (x2, a múltiplos de
                // 64).
                w.width = thumbnailRequestWidth(nodeParts(*box, false).identity.w);
            }
            plugins.push_back(w);
        }
    const juce::ScopedValueSetter<bool> guard(syncingThumbs_, true);
    for (const auto& node : plugins)
    {
        if (!wanted || node.revision == 0)
        {
            canvas_.setThumbnail(node.plugin, {});
            continue;
        }
        if (!node.onScreen)
            continue; // fuera de pantalla: no se pide; al desplazarse hasta él, `visibleAreaChanged` lo pide
        SlotThumbnail published;
        published.revision = node.revision;
        published.width = published.height = 1; // sólo importa que haya miniatura publicada
        if (thumbRequests_.shouldRequest(node.plugin, published, node.width, true))
        {
            // Se anota antes de pedir: la fuente puede avisar de forma síncrona (mock) y volver a entrar por refresh().
            thumbRequests_.markRequested(node.plugin, node.revision, node.width);
            if (source_.requestThumbnail(node.plugin, node.width) != CommandResult::Ok)
                thumbRequests_.forget(node.plugin);
        }
        canvas_.setThumbnail(node.plugin, thumbCache_.imageFor(node.plugin, source_.thumbnailPayload(node.plugin)));
    }
}

void ChainView::pinch(double factor)
{
    const auto now = juce::Time::getMillisecondCounter();
    if (now - pinchLast_ > 400) // un gesto nuevo: no arrastra lo acumulado del anterior
        pinchAccum_ = 1.0;
    pinchLast_ = now;
    const int steps = pinchSteps(pinchAccum_, factor);
    if (steps > 0)
        setZoomLevel(overviewZoom_ > 0.0 ? 0 : zoomLevel_ + 1);
    else if (steps < 0)
    {
        if (overviewZoom_ > 0.0)
            return;
        if (zoomLevel_ > 0)
            setZoomLevel(zoomLevel_ - 1);
        else
            fitToScreen();
    }
}

void ChainView::styleChanged()
{
    for (auto* c : std::initializer_list<WsComponent*>{&canvas_, &side_, &column_, &overlay_, &helpSheet_, &levelEntry_,
                                                       &receives_})
        c->setStyle(theme(), density());
    for (auto* b : {&close_, &prev_, &next_, &toLinear_, &zoomOut_, &zoomIn_, &thumbs_, &addPlugin_, &fit_, &help_,
                    &removeChannel_})
        b->setStyle(theme().mode(), density(), currentTextScale()); // WS-142: botones del sistema v2 (icono + texto)
    // WS-142: las barras de desplazamiento del lienzo con colores del tema (antes el de JUCE por defecto, azulado).
    for (auto* bar : {&viewport_.getVerticalScrollBar(), &viewport_.getHorizontalScrollBar()})
    {
        bar->setColour(juce::ScrollBar::thumbColourId, theme().textSecondary().withAlpha(0.55f));
        bar->setColour(juce::ScrollBar::trackColourId, theme().surface());
        bar->setColour(juce::ScrollBar::backgroundColourId, theme().surface());
    }
    resized();
    applyState();
}

int ChainView::bandsHeight() const
{
    const auto m = metricsFor(density());
    return m.controlHeight + 2 * std::min(m.gap, 8); // WS-142: una sola banda (Normal 60 px, Táctil 72 px)
}

void ChainView::resized()
{
    const auto m = metricsFor(density());
    const int ctl = m.controlHeight;
    const int vgap = std::min(m.gap, 8);
    auto area = getLocalBounds();
    topBand_ = area.removeFromTop(bandsHeight());
    toolBand_ = {};

    // WS-142: una sola banda con el lenguaje de la fila del panel de plugin:
    // [‹] [Volver a cadena, sólo en modo foco] título [›] [+ Plugin] [ajustar] [Quitar] [− 100 % +]
    // [?]. Sin botón «Rack» (la franja de modos navega). Si el título se queda sin sitio los rótulos pasan a icono.
    auto r = topBand_.reduced(m.margin, vgap);
    const auto place = [&](IconButton& b, bool fromLeft)
    {
        if (!b.isVisible())
            return;
        const int w = std::max(b.idealWidth(), ctl);
        auto cell = fromLeft ? r.removeFromLeft(w) : r.removeFromRight(w);
        b.setBounds(cell);
        (fromLeft ? r.removeFromLeft(m.gap) : r.removeFromRight(m.gap));
    };
    // Nivel 0: todos los rótulos; 1: sin los de «Volver a cadena» y los «+»; 2: además «Quitar canal» queda en el
    // icono.
    const auto setLabels = [&](int level)
    {
        const bool on = level == 0;
        toLinear_.setText(on ? utf8("Volver a cadena") : juce::String());
        addPlugin_.setText(on ? utf8("Plugin") : juce::String());
        thumbs_.setText(on ? utf8("Miniaturas") : juce::String()); // WS-210: con la barra estrecha, sólo icono
    };
    const auto neededWidth = [&]
    {
        int w = 0;
        for (auto* b :
             {&prev_, &next_, &addPlugin_, &fit_, &toLinear_, &removeChannel_, &zoomOut_, &zoomIn_, &thumbs_, &help_})
            if (b->isVisible())
                w += std::max(b->idealWidth(), ctl) + m.gap;
        return w + std::max(ctl + 12, 5 * m.fontHeight);
    };
    setLabels(0);
    if (r.getWidth() - neededWidth() < 22 * m.fontHeight)
        setLabels(1);

    place(prev_, true);
    place(toLinear_, true);
    place(removeChannel_, false); // al extremo derecho, separado del zoom y la ayuda
    r.removeFromRight(2 * m.gap);
    place(help_, false);
    place(zoomIn_, false);
    zoomArea_ = r.removeFromRight(std::max(ctl + 12, 5 * m.fontHeight));
    place(zoomOut_, false);
    place(thumbs_, false); // WS-210: junto al zoom
    place(fit_, false);
    place(addPlugin_, false);
    place(next_, false);
    titleArea_ = r.reduced(m.gap, 0);

    // WS-163 (b): [lienzo] [panel de la selección] [columna «Salida y envíos»]. La columna es fija; si con el panel
    // abierto el lienzo quedara por debajo de dos columnas de nodo, el panel tapa la columna mientras está abierto.
    const bool sideVisible = side_.isVisible();
    split_ = splitChainWidth(area.getWidth(), density(), sideVisible);
    const bool columnShown = state_.valid && !split_.coversColumn;
    juce::Rectangle<int> columnArea;
    if (state_.valid)
        columnArea = area.removeFromRight(split_.column).withTrimmedLeft(m.gap);
    column_.setBounds(columnArea);
    column_.setVisible(columnShown);
    receives_.setBounds(getLocalBounds()); // WS-163 (c): capa sobre toda la vista (la caja se coloca ella sola)
    if (sideVisible)
    {
        juce::Rectangle<int> sideArea;
        if (split_.coversColumn)
            sideArea = columnArea.isEmpty() ? area.removeFromRight(split_.panel).withTrimmedLeft(m.gap) : columnArea;
        else
            sideArea = area.removeFromRight(split_.panel).withTrimmedLeft(m.gap);
        sideArea = sideArea.reduced(0, m.gap);
        side_.setBounds(sideArea.withHeight(std::min(side_.idealHeight(), sideArea.getHeight())));
        if (split_.coversColumn)
            side_.toFront(false);
    }
    const int thickness = density() == Density::Touch ? 20 : 14;
    viewport_.setScrollBarThickness(thickness); // WS-080: se ven y se agarran
    viewport_.setBounds(area);

    // Línea de estado dentro del lienzo, abajo a la izquierda, fija (no se mueve con el desplazamiento): ruta/latencia
    // del canal y barra de presupuesto, sobre fondo de superficie para que se lea sobre cables y nodos.
    statusArea_ = infoArea_ = budgetArea_ = {};
    if (infoText_.isNotEmpty() || budget_.level != BudgetLevel::None)
    {
        const int pad = m.gap + 4;
        const int h = m.fontHeight + 14;
        int infoW = 0;
        if (infoText_.isNotEmpty())
        {
            juce::AttributedString text;
            appendLabelValue(text, infoText_, theme(), density(), theme().textSecondary(), theme().textPrimary(), true);
            juce::TextLayout layout;
            layout.createLayout(text, 4000.0f);
            infoW = static_cast<int>(std::ceil(layout.getWidth())) + 2 * pad;
        }
        const int budgetW = budget_.level != BudgetLevel::None ? 17 * m.fontHeight : 0;
        const int maxW = std::max(0, area.getWidth() - 2 * m.margin);
        const int total = std::min(infoW + budgetW, maxW);
        statusArea_ = juce::Rectangle<int>(area.getX() + m.margin, area.getBottom() - thickness - h - 6, total, h);
        auto strip = statusArea_;
        if (budgetW > 0)
            budgetArea_ = strip.removeFromRight(std::min(budgetW, strip.getWidth()));
        infoArea_ = strip.reduced(pad, 0);
    }
    overlay_.setBounds(getLocalBounds());
    helpSheet_.setBounds(getLocalBounds());
    levelEntry_.setBounds(getLocalBounds());
    layoutCanvas();
    if (bubbleVisible_)
        dismissHelpBubble();
}

void ChainView::layoutCanvas()
{
    const int w = std::max(canvas_.contentWidth(), viewport_.getMaximumVisibleWidth());
    // WS-142: hueco al pie para la línea de estado fija, de modo que el último nodo no quede debajo de ella.
    const int reserve = statusArea_.isEmpty() ? 0 : statusArea_.getHeight() + 12;
    const int h = std::max(canvas_.contentHeight() + reserve, viewport_.getMaximumVisibleHeight());
    canvas_.setSize(w, h);
    canvas_.setEmptyHintWidth(viewport_.getMaximumVisibleWidth());
}

void ChainView::paint(juce::Graphics& g)
{
    const auto& t = theme();
    const auto tk = tokensFor(t.mode());
    const auto col = [](std::uint32_t argb) { return juce::Colour(static_cast<juce::uint32>(argb)); };
    g.fillAll(col(tk.bg));
    // Barra de la Cadena (maqueta: `surface` con un filete inferior): el canal, los botones y el zoom.
    g.setColour(col(tk.surface));
    g.fillRect(topBand_);
    g.setColour(col(tk.line));
    g.fillRect(topBand_.getX(), topBand_.getBottom() - 1, topBand_.getWidth(), 1);

    // Selector de canal: «[N] Nombre» en un chip con el número en bloque inverso (el color del canal, tinta #111; sin
    // color, `fg` con tinta `bg`), como la cabecera de la tira del Rack. Entre los chevrones ‹ ›.
    const auto& fonts = FontRegistry::instance();
    const auto nameFont = fonts.consoleFont(ConsoleRole::ChannelName, density());
    const juce::String text = titleText_;
    const juce::String dot = juce::String(" ") + juce::String::charToString(static_cast<juce::juce_wchar>(0xb7)) + " ";
    const int sep = text.indexOf(dot);
    const bool numbered = state_.valid && sep > 0 && text.substring(0, sep).containsOnly("0123456789");
    if (numbered && titleArea_.getWidth() > 0)
    {
        const juce::String number = text.substring(0, sep);
        const juce::String name = text.substring(sep + dot.length());
        const int chipH = titleArea_.getHeight();
        const int side = std::max(chipH * 5 / 8, 20);
        const int pad = std::max(chipH / 3, 10);
        const int nameW = juce::GlyphArrangement::getStringWidthInt(nameFont, name);
        const int want = pad + side + pad * 2 / 3 + nameW + pad;
        const int w = std::min(want, titleArea_.getWidth());
        const juce::Rectangle<int> chip(titleArea_.getCentreX() - w / 2, titleArea_.getY(), w, chipH);
        g.setColour(col(tk.surface2));
        g.fillRect(chip);
        const bool coloured = state_.colourArgb != 0;
        const juce::Rectangle<int> block(chip.getX() + pad, chip.getY() + (chipH - side) / 2, side, side);
        g.setColour(col(coloured ? state_.colourArgb : tk.fg));
        g.fillRect(block);
        g.setColour(col(coloured ? kFillInk : tk.bg));
        g.setFont(fonts.fontForEm(std::max(12.0f, static_cast<float>(side) * 0.6f), true, true));
        g.drawText(number, block, juce::Justification::centred, false);
        g.setColour(col(tk.fg));
        g.setFont(nameFont);
        g.drawText(name, chip.getX() + pad + side + pad * 2 / 3, chip.getY(),
                   chip.getRight() - pad - (block.getRight() + pad * 2 / 3), chipH, juce::Justification::centredLeft,
                   true); // con «…» si no cabe
    }
    else
    {
        g.setColour(col(tk.fg));
        g.setFont(nameFont);
        g.drawText(titleText_, titleArea_, juce::Justification::centred, true);
    }
    g.setFont(fonts.consoleFont(ConsoleRole::Stat, density()));
    g.setColour(col(tk.fg2));
    g.drawFittedText(zoomText_, zoomArea_, juce::Justification::centred, 1);
}

// WS-048 (b): "[=====>    ] 4,2 / 5 ms dentro". Verde / ámbar / rojo, y el nivel también va en palabras (no sólo en
// color).
void ChainView::paintBudget(juce::Graphics& g) const
{
    if (budgetArea_.isEmpty() || budget_.level == BudgetLevel::None)
        return;
    const auto& t = theme();
    const auto p = t.palette();
    const auto fill = Theme::colour(budget_.level == BudgetLevel::Ok        ? p.meterGreen
                                    : budget_.level == BudgetLevel::Warning ? p.meterAmber
                                                                            : p.meterRed);
    const int fh = metricsFor(density()).fontHeight;
    auto area = budgetArea_.reduced(spacing::xs, 0);
    const int barH = std::max(8, fh / 2);
    auto track = area.removeFromLeft(std::clamp(area.getWidth() / 3, 3 * fh, 6 * fh));
    track = track.withSizeKeepingCentre(track.getWidth(), barH);
    g.setColour(Theme::colour(p.meterBackground));
    g.fillRoundedRectangle(track.toFloat(), 3.0f);
    g.setColour(fill);
    g.fillRoundedRectangle(
        track.toFloat().withWidth(std::max(4.0f, static_cast<float>(track.getWidth()) * budget_.fraction)), 3.0f);
    g.setColour(t.outline());
    g.drawRoundedRectangle(track.toFloat(), 3.0f, 1.0f);
    area.removeFromLeft(spacing::s);
    g.setColour(budget_.level == BudgetLevel::Over ? fill : t.textPrimary());
    g.setFont(t.uiFont(density(), budget_.level == BudgetLevel::Over));
    g.drawFittedText(fromStd(budget_.text) + utf8(" \xc2\xb7 ") + fromStd(budget_.word), area,
                     juce::Justification::centredLeft, 1);
}

void ChainView::paintStatus(juce::Graphics& g) const
{
    if (!statusShown())
        return;
    const auto& t = theme();
    g.setColour(t.surface());
    g.fillRoundedRectangle(statusArea_.toFloat(), themedRadius(theme(), density()));
    g.setColour(t.outline());
    g.drawRoundedRectangle(statusArea_.toFloat().reduced(0.5f), themedRadius(theme(), density()), 1.0f);
    if (infoText_.isNotEmpty() && !infoArea_.isEmpty())
    {
        juce::Colour label = t.textSecondary(), value = t.textPrimary();
        if (draft_.active())
            label = value = t.selection();
        else if (showMode_)
            label = value = t.stateFill(ControlState::Bypass);
        juce::AttributedString text;
        appendLabelValue(text, infoText_, t, density(), label, value, true);
        text.setJustification(juce::Justification::centredLeft);
        text.setWordWrap(juce::AttributedString::none);
        text.draw(g, infoArea_.toFloat().withHeight(static_cast<float>(infoArea_.getHeight())));
    }
    paintBudget(g);
}

void ChainView::paintOverChildren(juce::Graphics& g)
{
    paintStatus(g);
    if (!bubbleVisible_ || helpSheetOpen_ || overlayOpen_)
        return;
    const auto& t = theme();
    const auto m = metricsFor(density());
    const float radius = themedRadius(theme(), density());
    g.setColour(t.surface());
    g.fillRoundedRectangle(bubbleRect_.toFloat(), radius);
    g.setColour(t.selection());
    g.drawRoundedRectangle(bubbleRect_.toFloat(), radius, 2.0f);
    auto area = bubbleRect_.reduced(m.gap + 2);
    g.setColour(t.textPrimary());
    g.setFont(t.uiFont(density(), true));
    g.drawFittedText(bubbleTitle_, area.removeFromTop(m.fontHeight + 2), juce::Justification::centredLeft, 1);
    juce::AttributedString a;
    a.setJustification(juce::Justification::topLeft);
    a.append(bubbleText_, t.uiFont(density()), t.textSecondary());
    juce::TextLayout layout;
    layout.createLayout(a, static_cast<float>(area.getWidth()));
    layout.draw(g, area.toFloat());
}

bool ChainView::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (helpSheetOpen_)
            closeHelpSheet();
        else if (bubbleVisible_)
            dismissHelpBubble();
        else if (overlayOpen_)
            closeOverlay();
        else if (draft_.active())
            cancelConnect();
        else
            return false;
        return true;
    }
    return false;
}

void ChainView::say(const juce::String& text, NoticeClass cls)
{
    if (onStatus)
        onStatus(text, cls);
}

void ChainView::report(CommandResult result, const juce::String& okText)
{
    refresh();
    if (onResult)
        onResult(result, okText);
}

// ---- Estado
// --------------------------------------------------------------------------------------------------------------

void ChainView::setChannel(ChannelId channel)
{
    channel_ = channel;
    selectedNode_ = NodeId{};
    selectedEdge_ = -1;
    draft_.cancel();
    closeOverlay();
    closeHelpSheet();
    dismissHelpBubble();
    cancelAddPlugin();
    receives_.setVisible(false); // WS-163 (c): «Recibe de» es de un bus; otro canal, otra lista
    revealNewBus_ = false;
    refresh();
}

void ChainView::refresh()
{
    const auto& rack = source_.state();
    showMode_ = rack.showMode;
    ChainState next = source_.chainState(channel_);
    if (!next.valid && !rack.channels.empty())
    {
        const bool hasPreferred =
            afterRemoval_.isValid() && std::any_of(rack.channels.begin(), rack.channels.end(),
                                                   [this](const ChannelView& c) { return c.id == afterRemoval_; });
        channel_ = hasPreferred ? afterRemoval_ : rack.channels.front().id;
        afterRemoval_ = ChannelId{};
        next = source_.chainState(channel_);
    }
    if (next.valid && state_.valid && next.channel != state_.channel)
    {
        selectedNode_ = NodeId{};
        selectedEdge_ = -1;
        draft_.cancel();
    }
    state_ = std::move(next);
    if (state_.valid)
    {
        const auto* library = dynamic_cast<const IPluginLibrarySource*>(&source_);
        const std::span<const PluginDescription> catalog = library != nullptr
                                                               ? std::span<const PluginDescription>(library->catalog())
                                                               : std::span<const PluginDescription>();
        const ChannelView* channelView = nullptr;
        for (const auto& c : rack.channels)
            if (c.id == state_.channel)
                channelView = &c;
        enrichChainNodes(state_, catalog, channelView, devicePortCount(rack, true), devicePortCount(rack, false));
        // WS-166 (a): saliendo por un grupo, el fin de canal dice «→ 5 Batería» (o «Sal 1-2 + 5 Batería»), no «Sal -».
        if (channelView != nullptr && channelView->outBus.isValid())
            for (auto& n : state_.nodes)
                if (n.kind == ChainNodeKind::Output)
                    n.badge = (channelView->out.empty() ? std::string("\xE2\x86\x92 ") : std::string()) +
                              groupRouteCaption(rack, *channelView);
        // WS-163 (a): el lienzo es el de la Consola (lo de dentro del canal); los envíos y el fader viven en la columna
        // (WS-163 b) y siguen en `state_.sends` para el informe.
        state_ = consoleCanvas(state_);
        // WS-163 (c): la Entrada de un bus dice «RECIBE DE · N canales» y el resumen (los envíos que llegan ya no son
        // bloques del lienzo: se ven y se editan en el panel).
        if (state_.isBus)
            applyBusReceives(state_, busReceives(rack, channel_));
    }
    if (selectedNode_.value != 0 && state_.findNode(selectedNode_) == nullptr)
        selectedNode_ = NodeId{};
    if (selectedEdge_ >= static_cast<int>(state_.edges.size()))
        selectedEdge_ = -1;
    if (draft_.active() && state_.findNode(draft_.source()) == nullptr)
        draft_.cancel();
    if (selectNewPlugin())
    {
        // WS-203: el motor deja el plugin nuevo conectado (en serie, en paralelo o antes del fader); sólo si llegó
        // suelto (una sesión antigua o un motor sin colocación) se avisa de que hay que conectarlo.
        const bool connected = std::any_of(state_.edges.begin(), state_.edges.end(), [this](const ChainEdgeView& e)
                                           { return e.to == selectedNode_ && e.port == InputPort::Main; });
        // Conectado: no se dice nada más (el aviso de la biblioteca, «… añadido a Canal 1», basta).
        if (!connected)
            say(utf8("Plugin a\xc3\xb1"
                     "adido: con\xc3\xa9"
                     "ctalo con sus cables"),
                NoticeClass::GestureHint);
    }
    applyState();
    syncThumbnails();
}

// WS-214: la línea de sólo lectura de la Entrada («+6,0 dB») sólo existe con la ganancia de entrada distinta de 0 dB y
// un motor que publica las claves; la geometría (zona de la línea) cambia con eso, así que va antes de `setState`.
void ChainView::refreshStageGains()
{
    ChainCanvas::InputGainLine line;
    if (state_.valid)
        for (const auto& c : source_.state().channels)
            if (c.id == state_.channel && stageGainsShown(c) && snapStageDb(c.inputGainDb) != 0.0f)
            {
                line.shown = true;
                line.db = snapStageDb(c.inputGainDb);
            }
    canvas_.setInputGainLine(line);
}

void ChainView::applyState()
{
    refreshStageGains(); // WS-214: antes de `setState`: la geometría depende de si hay línea de ganancia
    canvas_.setState(state_);
    canvas_.setTapMarkers(tapMarkersFor(source_.state(), state_)); // WS-166 (b)
    canvas_.setLocked(showMode_);
    canvas_.setSelection(selectedNode_, selectedEdge_);
    canvas_.setDraft(draft_.source());
    canvas_.setEmptyHint(isChainEmpty(state_) ? fromStd(emptyChainText()) : juce::String());

    titleText_ = state_.valid ? fromStd(chainTitle(state_)) : utf8("Sin canales");
    setDescription(state_.valid ? fromStd(chainShapeNote(state_)) : juce::String()); // WS-142: sustituye al tooltip
    budget_ = state_.valid ? budgetBar(source_.state().latencyBudgetMs, channelOwnLatencyMs(state_)) : BudgetBar{};
    zoomText_ = zoomLabel(overviewZoom_ > 0.0 ? overviewZoom_ : kZoomLevels[zoomLevel_]);
    if (draft_.active())
        infoText_ = fromStd(armedBarText(state_, draft_.source()));
    else if (showMode_)
        infoText_ =
            utf8("MODO SHOW \xc2\xb7 routing bloqueado \xc2\xb7 ") + fromStd(routeLatencyText(state_, selectedNode_));
    else
        infoText_ = fromStd(routeLatencyText(state_, selectedNode_));

    toLinear_.setAlpha(state_.canReturnToLinear && !showMode_ ? 1.0f : kDimmed);
    toLinear_.setVisible(state_.valid && state_.canReturnToLinear); // WS-142: fuera del modo foco no ocupa sitio
    addPlugin_.setAlpha(showMode_ ? kDimmed : 1.0f);
    fit_.setAlpha(state_.valid ? 1.0f : kDimmed);
    {
        const auto plan = removePlan();
        removeLabel_ = fromStd(plan.actionText);
        removeChannel_.setAccessibleName(removeLabel_); // sólo icono: el nombre es el título accesible
        // WS-142: atenuado (SHOW), el motivo también se dice sin pulsar.
        removeChannel_.setDescription(plan.allowed() ? juce::String() : fromStd(plan.blockReason));
        removeChannel_.setAlpha(plan.allowed() ? 1.0f : kDimmed);
    }
    thumbs_.setToggled(chainThumbs_);
    thumbs_.setAlpha(overviewZoom_ > 0.0 ? kDimmed : 1.0f); // WS-210: en la vista general no se ven (sigue funcionando)
    zoomOut_.setAlpha(zoomLevel_ > 0 && overviewZoom_ <= 0.0 ? 1.0f : kDimmed);
    zoomIn_.setAlpha(zoomLevel_ + 1 < static_cast<int>(std::size(kZoomLevels)) ? 1.0f : kDimmed);
    prev_.setAlpha(source_.state().channels.size() > 1 ? 1.0f : kDimmed);
    next_.setAlpha(source_.state().channels.size() > 1 ? 1.0f : kDimmed);

    updateSidePanel();
    const auto columnState = columnData();
    // WS-214: el nodo SALIDA enseña la misma salida que la celda «Va a» de la columna, sin el prefijo («Sal 1-2 ▾»)
    {
        auto route = columnState.route;
        if (route.startsWith(utf8("Va a: ")))
            route = route.substring(6);
        canvas_.setRouteText(route);
    }
    column_.setData(columnState); // WS-163 (b): sólo reconstruye las filas si cambian los buses o las keys
    if (revealNewBus_ && column_.rowCount() > static_cast<int>(revealRowsBefore_))
    {
        column_.scrollToEnd(); // WS-163 (c): el bus recién creado queda a la vista (su fila está al final)
        revealNewBus_ = false;
    }
    if (receives_.isOpen())
    {
        if (state_.valid && state_.isBus)
            receives_.setData(receivesData());
        else
            receives_.setVisible(false);
    }
    resized();
    repaint();
}

void ChainView::updateSidePanel()
{
    side_.clear();
    const bool show = state_.valid && !panelHeldBack_ && (selectedNode_.value != 0 || selectedEdge_ >= 0);
    if (show)
    {
        if (const auto* node = state_.findNode(selectedNode_); node != nullptr)
        {
            {
                const NodeId nid = node->id;
                side_.addLine(fromStd(node->label), true);
                side_.addLine(fromStd(kindText(node->kind)));
                if (const auto note = chainShapeNote(state_); !note.empty()) // WS-142: el motivo del grafo, aquí
                    side_.addLine(fromStd(note), false, false, 2);
                side_.addLine(fromStd(helpForNode(*node, state_.isBus).shortText), false, false, 3); // WS-124
                side_.addLine(fromStd(routeLatencyText(state_, nid)), false, true, 2);
                if (!node->badge.empty() && node->kind != ChainNodeKind::Pre)
                    side_.addLine(fromStd(node->badge), true);
                if (const auto caption = joinCaption(state_, *node); !caption.empty()) // WS-163 (a): el ⊕
                    side_.addLine(utf8("\xe2\x8a\x95 ") + fromStd(caption), true, false, 2);
                if (node->kind == ChainNodeKind::Plugin)
                {
                    const PluginId pid = node->plugin;
                    help::set(side_.addButton("Abrir", [this, pid] { openPlugin(pid); }), "chain.side-open");
                }
                if (hasConnectableOutput(node->kind))
                {
                    auto& b = side_.addButton(utf8("Conectar desde aqu\xc3\xad"), [this, nid] { tapOutPort(nid); });
                    b.setAlpha(showMode_ ? kDimmed : 1.0f);
                    help::set(b, "chain.side-connect");
                }
                if (hasNodeMenu(node->kind))
                    help::set(side_.addButton(utf8("Opciones..."), [this, nid] { openMenu(nid); }),
                              "chain.side-options");
                // WS-200: seleccionar Entrada o Salida ya no ofrece «Quitar canal» (sigue en la papelera de la barra).
            }
        }
        else if (selectedEdge_ >= 0)
        {
            const auto& e = state_.edges[static_cast<std::size_t>(selectedEdge_)];
            const auto* a = state_.findNode(e.from);
            const auto* b = state_.findNode(e.to);
            side_.addLine("Cable", true);
            side_.addLine(fromStd((a != nullptr ? a->label : std::string("?")) + " -> " +
                                  (b != nullptr ? b->label : std::string("?"))),
                          false, false, 2);
            side_.addLine(e.port == InputPort::Sidechain ? utf8("Entrada: key (sidechain)")
                                                         : utf8("Entrada: principal"));
            if (const auto* help = helpForEdge(e)) // WS-124
                side_.addLine(fromStd(help->shortText), false, false, 3);
            if (state_.pathLatencyKnown)
                side_.addLine(fromStd(latencyTextFor(state_, e.latencyMs)), false, true);
            if (e.pdcDelayMs >= 0.05f)
                side_.addLine(utf8("El PDC a\xc3\xb1"
                                   "ade ") +
                                  fromStd(formatNumberText(static_cast<double>(e.pdcDelayMs), 1)) +
                                  utf8(" ms aqu\xc3\xad"),
                              false, false, 2);
            if (e.fixed)
                side_.addLine(utf8("Cable fijo: lo a\xc3\xb1"
                                   "ade siempre el motor"),
                              false, false, 2);
            auto& rm = side_.addButton("Quitar cable", [this] { removeSelectedEdge(); });
            rm.setAlpha(e.fixed || showMode_ ? kDimmed : 1.0f);
            help::set(rm, "chain.side-edge-remove");
        }
    }
    side_.setVisible(show);
}

// ---- Acciones
// --------------------------------------------------------------------------------------------------------------

void ChainView::stepChannel(int delta)
{
    const auto& channels = source_.state().channels;
    if (channels.empty())
        return;
    int index = 0;
    for (std::size_t i = 0; i < channels.size(); ++i)
        if (channels[i].id == channel_)
            index = static_cast<int>(i);
    const int next = std::clamp(index + delta, 0, static_cast<int>(channels.size()) - 1);
    if (next != index)
        setChannel(channels[static_cast<std::size_t>(next)].id);
}

void ChainView::selectNode(NodeId node)
{
    cancelAddPlugin(); // el usuario eligió otra cosa: ya no se espera el plugin de la biblioteca
    selectedNode_ = state_.findNode(node) != nullptr ? node : NodeId{};
    selectedEdge_ = -1;
    applyState();
    if (selectedNode_.isValid() && nodeSpace(selectedNode_) == NodeSpace::Plugin && onPluginSelected)
        onPluginSelected(PluginId{nodeNumber(selectedNode_)});
}

void ChainView::selectEdge(int edgeIndex)
{
    selectedEdge_ = edgeIndex >= 0 && edgeIndex < static_cast<int>(state_.edges.size()) ? edgeIndex : -1;
    selectedNode_ = NodeId{};
    applyState();
}

void ChainView::clearSelection()
{
    selectedNode_ = NodeId{};
    selectedEdge_ = -1;
    applyState();
}

void ChainView::tapOutPort(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || !hasConnectableOutput(n->kind))
        return;
    if (showMode_) // WS-080: en SHOW no se arma nada; se dice por qué
    {
        draft_.cancel();
        say(utf8("Modo SHOW: el routing est\xc3\xa1 bloqueado. Salir de SHOW para conectar"),
            NoticeClass::CommandError);
        // WS-253 (b), CA-b2: el dueño recibe el resultado (`Locked`) para repintar, pero el motivo genérico que éste
        // produciría ya lo dijo, más concreto, la línea de arriba. Ronda 5 (O-b2): la marca `resultExplained_` vale
        // sólo durante esta llamada y sólo afecta a ESTE resultado; `RackView::report` no descarta nada más.
        resultExplained_ = true;
        report(CommandResult::Locked);
        resultExplained_ = false;
        return;
    }
    const auto outcome = draft_.tapOutput(node);
    selectedNode_ = outcome == ConnectDraft::Outcome::Cancelled ? NodeId{} : node;
    selectedEdge_ = -1;
    if (outcome == ConnectDraft::Outcome::Cancelled)
        say(utf8("Conexi\xc3\xb3n cancelada"), NoticeClass::Confirmation);
    else
        say(fromStd(armedText(state_, node)), NoticeClass::GestureHint);
    applyState();
    if (isShowing())
        grabKeyboardFocus();
}

void ChainView::tapInPort(NodeId node, InputPort port)
{
    ConnectRequest request;
    if (draft_.tapInput(node, port, request) == ConnectDraft::Outcome::Ready)
    {
        connectRequest(request);
        return;
    }
    // WS-204: el puerto key sin una conexión a medias ya no es un callejón sin salida: abre «Key desde…».
    if (port == InputPort::Sidechain && tapKeyCell(node))
        return;
    say(utf8("Toca primero la salida de origen (el punto del borde derecho de un nodo)"), NoticeClass::GestureHint);
}

void ChainView::cancelConnect()
{
    if (!draft_.active())
        return;
    draft_.cancel();
    say(utf8("Conexi\xc3\xb3n cancelada"), NoticeClass::Confirmation);
    applyState();
}

void ChainView::connectRequest(const ConnectRequest& request)
{
    const auto from = endpointOf(state_, request.from);
    const auto to = endpointOf(state_, request.to);
    if (!from || !to)
    {
        say(utf8("No se puede conectar ah\xc3\xad"), NoticeClass::CommandError);
        applyState();
        return;
    }
    selectedNode_ = NodeId{};
    selectedEdge_ = -1;
    report(source_.connect(channel_, *from, *to, request.port), utf8("Cable creado"));
}

bool ChainView::cellTapAsBody(NodeId node)
{
    switch (cellTapFor(state_, draft_.active(), draft_.source(), node))
    {
    case CellTap::Act:
        return false;
    case CellTap::Connect:
        tapInPort(node, InputPort::Main);
        return true;
    case CellTap::SelectNode:
        draft_.cancel();
        if (tapReceives(node)) // WS-163 (c): la Entrada de un bus abre «Recibe de»
            return true;
        selectNode(node);
        return true;
    }
    return false;
}

void ChainView::onCanvasTap(const Hit& hit)
{
    dismissHelpBubble();
    switch (hit.kind)
    {
    case HitKind::MenuButton:
        draft_.cancel();
        openMenu(hit.node);
        break;
    case HitKind::OutPort:
        tapOutPort(hit.node);
        break;
    case HitKind::InPortMain:
        tapInPort(hit.node, InputPort::Main);
        break;
    case HitKind::InPortKey:
        tapInPort(hit.node, InputPort::Sidechain);
        break;
    case HitKind::KeyCell:
        if (draft_.active())
            tapInPort(hit.node, InputPort::Sidechain); // con una conexión armada conecta a la key, como el puerto
        else
            tapKeyCell(hit.node);
        break;
    case HitKind::PatchCell:
        tapPatchCell(); // WS-163 (a)
        break;
    case HitKind::RouteCell:
        if (!cellTapAsBody(hit.node))
            openRoutePicker(); // WS-214
        break;
    case HitKind::GainCell:
        column_.focusInputGain(); // WS-214: la línea de la Entrada lleva el foco a la fila «Ganancia de entrada»
        break;
    case HitKind::Node:
    {
        if (overviewZoom_ > 0.0)
        {
            leaveOverview(hit.node);
            break;
        }
        const auto* n = state_.findNode(hit.node);
        // Con un borrador abierto, tocar el cuerpo de un nodo que admite entrada principal conecta ahí.
        if (draft_.active() && n != nullptr && acceptsConnection(*n, InputPort::Main) && hit.node != draft_.source())
            tapInPort(hit.node, InputPort::Main);
        else
        {
            draft_.cancel();
            if (!tapReceives(hit.node)) // WS-163 (c): la Entrada de un bus abre «Recibe de»
                selectNode(hit.node);
        }
        break;
    }
    case HitKind::Edge:
        draft_.cancel();
        selectEdge(hit.edge);
        break;
    case HitKind::None:
        if (draft_.active())
            cancelConnect();
        else
            clearSelection();
        break;
    }
}

void ChainView::tapCanvas(int x, int y)
{
    onCanvasTap(canvas_.hitAt({x, y}));
}

void ChainView::showOverlay(const juce::String& title, std::vector<ChoiceEntry> entries,
                            std::function<void(const std::string&)> pick, NodeId anchor, const juce::String& message,
                            std::optional<juce::Point<int>> at)
{
    juce::Point<int> where(metricsFor(density()).margin, bandsHeight());
    if (at.has_value())
        where = *at;
    else if (anchor.value != 0)
        if (const auto* box = canvas_.geometry().find(anchor))
        {
            const auto p =
                getLocalPoint(&canvas_, juce::Point<int>(box->menuButton.empty() ? box->rect.x : box->menuButton.x,
                                                         box->rect.y + box->rect.h));
            where = p;
        }
    dismissHelpBubble();
    overlayPick_ = std::move(pick);
    overlay_.setContent(title, std::move(entries), where, message);
    overlay_.setBounds(getLocalBounds());
    overlayOpen_ = true;
    overlay_.setVisible(true);
    overlay_.toFront(false);
    repaint();
}

void ChainView::closeOverlay()
{
    if (!overlayOpen_)
        return;
    overlayOpen_ = false;
    routeLatencyWarning_ = false;
    overlay_.setVisible(false);
    overlayPick_ = nullptr;
    if (panelHeldBack_) // WS-210: el panel del nodo que se había retirado para el menú vuelve a verse
    {
        panelHeldBack_ = false;
        applyState();
    }
    repaint();
}

void ChainView::openMenu(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || !hasNodeMenu(n->kind))
        return;
    // WS-210: «...» abre SOLO el menú. No selecciona el nodo: un panel abierto para otro nodo (o un cable) se cierra y
    // el del mismo nodo se retira mientras dura el menú y vuelve a verse al cerrarlo. Así no hay dos paneles con lo
    // mismo.
    if (overlayOpen_)
        closeOverlay();
    panelHeldBack_ = selectedNode_ == node;
    if (!panelHeldBack_)
    {
        selectedNode_ = NodeId{};
        selectedEdge_ = -1;
    }
    applyState();
    // Coherente con la celda ON/BYP (y el Rack): en CARGA, FALLO, FALTA o LIM. no hay bypass que ofrecer.
    const auto cs = canvas_.cardStateOfNode(node);
    auto entries = nodeMenuEntries(*n, showMode_, cs == CardState::Active || cs == CardState::Bypass);
    showOverlay(
        fromStd(n->label), std::move(entries),
        [this, node](const std::string& id)
        {
            closeOverlay();
            perform(id, node);
        },
        node);
}

void ChainView::toggleBypass(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin)
        return;
    perform("bypass", node); // el mismo camino que «Bypass» del menú del nodo (operativo también con SHOW)
}

OutputColumnData ChainView::columnData() const
{
    OutputColumnData d;
    d.valid = state_.valid;
    if (!d.valid)
        return d;
    const auto& rack = source_.state();
    d.showMode = showMode_;
    d.route = fromStd(routeCellText(state_));
    const ChannelView* self = nullptr;
    for (const auto& c : rack.channels)
        if (c.id == channel_)
        {
            d.faderDb = c.gainDb;
            self = &c;
            // WS-214: la ganancia de entrada tiene su fila (WS-215: la de salida de la cadena ya no existe)
            d.gainKnown = stageGainsShown(c);
            d.inputGainDb = snapStageDb(c.inputGainDb);
        }
    // WS-166 (a): saliendo por un grupo, «Va a: 6 Batería» (o «Sal 1-2 + 6 Batería») y «Hasta la PA» suma la latencia
    // de cada grupo por el que pasa («Voz 5,5 ms + Batería 1,3 ms = 6,8 ms»).
    std::vector<LatencyHop> hops;
    if (self != nullptr && self->outBus.isValid())
    {
        d.route = utf8("Va a: ") + fromStd(groupRouteCaption(rack, *self));
        std::vector<ChannelId> seen{channel_};
        for (auto next = self->outBus; next.isValid() && std::find(seen.begin(), seen.end(), next) == seen.end();)
        {
            seen.push_back(next);
            const auto group = source_.chainState(next);
            const ChannelView* view = nullptr;
            for (const auto& c : rack.channels)
                if (c.id == next)
                    view = &c;
            if (!group.valid || view == nullptr)
                break;
            hops.push_back({view->name, group.totalLatencyMs});
            next = view->outBus;
        }
    }
    const auto pa = paLatencyWithGroups(state_, hops);
    d.pa = fromStd(pa.text);
    d.paDetail = fromStd(pa.detail);
    d.rows = channelSendRows(rack, channel_, showMode_);
    fillSendTapTexts(d.rows, [this](ChannelId) { return state_; }); // WS-166 (b): de dónde sale cada envío
    d.keys = channelKeyRows(rack, channel_);
    return d;
}

void ChainView::wireColumn()
{
    column_.onRoute = [this]
    {
        dismissHelpBubble();
        openRoutePicker();
    };
    column_.onFaderChange = [this](float db)
    {
        // El mismo fader que el del Rack (`setTrimDb`); vale con SHOW (mezcla, no routing).
        const auto r = source_.setTrimDb(channel_, db);
        if (r != CommandResult::Ok && r != CommandResult::NoChange)
            report(r);
    };
    column_.onFaderValue = [this] { openLevelEntry(); };
    // WS-214: la ganancia de entrada de la cadena (una orden por décima mientras se arrastra); vale con SHOW (mezcla)
    column_.onGainChange = [this](float db) { applyInputGain(db); };
    column_.onGainValue = [this] { openGainEntry(); };
    column_.onSendLevel = [this](ChannelId bus, float db, bool released) { applySendLevel(bus, db, released); };
    column_.onSendValue = [this](ChannelId bus) { openLevelEntry(bus); };
    column_.onSendMute = [this](ChannelId bus) { toggleSendMute(bus); };
    column_.onSendPre = [this](ChannelId bus) { toggleSendPreOf(bus); };
    column_.onSendTap = [this](ChannelId bus) { openSendTapMenu(channel_, bus); };
    column_.onSendOpen = [this](ChannelId bus)
    {
        dismissHelpBubble();
        setChannel(bus); // la Cadena del bus
    };
    column_.onSendRemove = [this](ChannelId bus) { removeSendOf(bus); };
    column_.onSendBlocked = [this](ChannelId bus)
    {
        for (const auto& row : channelSendRows(source_.state(), channel_, showMode_))
            if (row.bus == bus && row.locked)
                say(fromStd(row.lockedReason), NoticeClass::CommandError); // el único aviso: por qué no se puede
    };
    column_.onKeyRemove = [this](NodeId send) { removeKey(send); };
    column_.onAddEffectBus = [this]
    {
        dismissHelpBubble();
        addEffectBus();
    };
    levelEntry_.onCancel = [this] { levelEntry_.close(); };
    wireReceives();
}

void ChainView::wireReceives()
{
    // Las filas de «Recibe de» se cablean con la clave «canal que manda»; el bus es siempre el de esta Cadena.
    receives_.onSendLevel = [this](ChannelId from, float db, bool released)
    { applySendLevel(from, channel_, db, released); };
    receives_.onSendValue = [this](ChannelId from) { openLevelEntry(from, channel_); };
    receives_.onSendMute = [this](ChannelId from) { toggleSendMute(from, channel_); };
    receives_.onSendPre = [this](ChannelId from) { toggleSendPreOf(from, channel_); };
    receives_.onSendTap = [this](ChannelId from) { openSendTapMenu(from, channel_); };
    receives_.onSendOpen = [this](ChannelId from)
    {
        dismissHelpBubble();
        setChannel(from); // la Cadena del canal que manda
    };
    receives_.onSendRemove = [this](ChannelId from) { removeSendOf(from, channel_); };
    receives_.onSendBlocked = [this](ChannelId from)
    {
        for (const auto& row : channelSendRows(source_.state(), from, showMode_))
            if (row.bus == channel_ && row.locked)
                say(fromStd(row.lockedReason), NoticeClass::CommandError); // el único aviso: por qué no se puede
    };
}

ReceivesData ChainView::receivesData() const
{
    ReceivesData d;
    if (!state_.valid || !state_.isBus)
        return d;
    const auto& rack = source_.state();
    d.valid = true;
    d.showMode = showMode_;
    d.title = fromStd(busReceives(rack, channel_).title);
    d.busName = fromStd(chainTitle(state_));
    d.members = fromStd(groupMembersText(rack, channel_)); // WS-166 (a): «Salen por aquí: 3 Bombo, 4 Caja»
    d.rows = busReceiveRows(rack, channel_, showMode_);
    fillSendTapTexts(d.rows, [this](ChannelId from) { return source_.chainState(from); }); // WS-166 (b)
    return d;
}

void ChainView::openReceives()
{
    if (!state_.valid || !state_.isBus)
        return;
    closeOverlay();
    dismissHelpBubble();
    receives_.open(receivesData());
}

void ChainView::closeReceives()
{
    receives_.close();
}

bool ChainView::tapReceives(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (!state_.valid || !state_.isBus || n == nullptr || n->kind != ChainNodeKind::Input)
        return false;
    draft_.cancel();
    openReceives();
    return true;
}

void ChainView::addEffectBus()
{
    if (!state_.valid)
        return;
    if (showMode_)
    {
        say(fromStd(effectBusShowReason()), NoticeClass::CommandError); // el único aviso: por qué no se puede
        return;
    }
    if (!onRequestEffectBus)
        return;
    revealRowsBefore_ = static_cast<std::size_t>(column_.rowCount());
    revealNewBus_ = true;
    onRequestEffectBus(channel_);
}

bool ChainView::rowPending(ChannelId emitter, ChannelId bus)
{
    return emitter == channel_ ? column_.isPending(bus) : receives_.isPending(emitter);
}

void ChainView::markRowPending(ChannelId emitter, ChannelId bus, float db)
{
    if (emitter == channel_)
        column_.markPending(bus, db);
    else
        receives_.markPending(emitter, db);
}

void ChainView::clearRowPending(ChannelId emitter, ChannelId bus)
{
    if (emitter == channel_)
        column_.clearPending(bus);
    else
        receives_.clearPending(emitter);
}

void ChainView::openRoutePicker()
{
    if (!state_.valid)
        return;
    const auto entries = goesToEntries(source_.state(), channel_, showMode_); // WS-166 (a): físicas y grupos
    if (entries.empty())
    {
        say(utf8("No hay salidas que elegir: el dispositivo de audio no est\xc3\xa1 disponible"),
            NoticeClass::CommandError);
        return;
    }
    std::vector<ChoiceEntry> choices;
    for (const auto& e : entries)
    {
        if (e.separatorBefore)
        {
            ChoiceEntry gap;
            gap.separator = true; // una línea entre las salidas físicas y los grupos
            choices.push_back(std::move(gap));
        }
        ChoiceEntry c;
        c.id = e.id;
        c.text = e.current ? e.text + "  \xC2\xB7 actual" : e.text; // la vigente lleva marca, como en el Rack
        c.current = e.current;
        c.dimmed = e.dimmed;
        c.reason = e.reason;
        choices.push_back(std::move(c));
    }
    showOverlay(
        utf8("Va a: ") + fromStd(state_.name), std::move(choices),
        [this, entries](const std::string& id)
        {
            closeOverlay();
            const auto it =
                std::find_if(entries.begin(), entries.end(), [&id](const RouteEntry& e) { return e.id == id; });
            if (it == entries.end())
                return;
            if (it->dimmed)
            {
                say(fromStd(it->reason), NoticeClass::CommandError); // el único aviso: por qué no se puede
                return;
            }
            if (it->kind == RouteEntry::Kind::NewGroup)
            {
                beginNewGroup(); // WS-166 (a): pide el nombre y crea el grupo con este canal dentro
                return;
            }
            // WS-166 (b): si cambiar la salida cambia la latencia de un grupo de salidas, se avisa antes.
            if (const auto latency = routeLatencyChanges(source_.state(), channel_, *it, channelLatencyFrom(source_));
                !latency.empty())
            {
                confirmRouteLatency(*it, latency);
                return;
            }
            // Un solo aviso, y sólo si falla: cuando sale bien la columna ya dice la nueva salida.
            report(applyGoesTo(source_, channel_, *it));
        },
        NodeId{}, showMode_ ? fromStd(routingShowReason()) : juce::String());
}

// WS-166 (b): «¿Cambiar la salida de «Voz»?» con lo que pasará («la salida 1-2 pasará de 5,5 a 8,2 ms») y Cancelar.
void ChainView::confirmRouteLatency(const RouteEntry& entry, const std::vector<OutputLatencyChange>& changes)
{
    showOverlay(
        fromStd(routeLatencyWarningTitle(state_.name)), routeLatencyWarningEntries(),
        [this, entry](const std::string& id)
        {
            closeOverlay();
            if (id == "route-latency-apply")
                report(applyGoesTo(source_, channel_, entry));
        },
        NodeId{}, fromStd(routeLatencyWarningText(changes)));
    routeLatencyWarning_ = true;
}

// WS-166 (b): «⋯» de una fila de envío -> menú «Toma». Como el «⋯» del módulo (WS-210/213): abre SOLO el menú; un panel
// abierto para otro nodo o cable se cierra y no se selecciona nada.
void ChainView::openSendTapMenu(ChannelId emitter, ChannelId bus)
{
    if (!state_.valid)
        return;
    const auto rows = channelSendRows(source_.state(), emitter, showMode_);
    const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
    if (it == rows.end())
        return;
    if (!it->exists())
    {
        say(fromStd(it->locked ? it->lockedReason : sendNeedsFaderNotice()), NoticeClass::CommandError);
        return;
    }
    if (overlayOpen_)
        closeOverlay();
    if (selectedNode_.value != 0 || selectedEdge_ >= 0)
    {
        selectedNode_ = NodeId{};
        selectedEdge_ = -1;
        applyState();
    }
    const auto chain = emitter == channel_ ? state_ : source_.chainState(emitter);
    auto entries = sendTapEntries(chain, it->tap, showMode_);
    for (auto& e : entries)
        if (e.current)
            e.text += "  \xC2\xB7 actual"; // la vigente lleva marca, como en «Va a» (QA C2)
    std::optional<juce::Point<int>> at;
    if (auto* row = emitter == channel_ ? column_.rowFor(bus) : receives_.rowFor(emitter))
        at = getLocalPoint(&row->more, juce::Point<int>(0, row->more.getHeight()));
    const auto send = it->send;
    showOverlay(
        fromStd(sendTapMenuTitle(*it, emitter != channel_)), entries,
        [this, emitter, send, entries](const std::string& id)
        {
            closeOverlay();
            const auto e =
                std::find_if(entries.begin(), entries.end(), [&id](const ChoiceEntry& c) { return c.id == id; });
            if (e == entries.end())
                return;
            if (e->dimmed)
            {
                say(fromStd(e->reason), NoticeClass::CommandError); // el único aviso: por qué no se puede
                return;
            }
            // Un solo aviso, y sólo si falla: cuando sale bien, la fila y el lienzo dicen la nueva toma.
            report(applySendTap(source_, emitter, send, id));
        },
        NodeId{}, showMode_ ? fromStd(sendTapShowReason()) : juce::String(), at);
}

// WS-166 (a): «+ Nuevo grupo…» con el panel de texto de la Cadena; propone «Grupo N». Una sola orden `channel.addBus`
// con `outFrom`: el grupo hereda la salida de este canal y el canal sale sólo por él.
void ChainView::beginNewGroup()
{
    if (!state_.valid)
        return;
    TextEntryPanel::Config config;
    config.title = utf8("Nuevo grupo");
    config.summary =
        utf8("Este canal sale por el grupo en vez de por su salida; otros canales pueden salir por el mismo.");
    config.nameLabel = utf8("Nombre");
    config.initialName = fromStd(proposedGroupName(source_.state()));
    config.confirmText = utf8("Crear");
    levelEntryBus_ = ChannelId{};
    levelEntry_.setStyle(theme(), density());
    levelEntry_.setBounds(getLocalBounds());
    levelEntry_.onSubmit = [this](const juce::String& name, const juce::String&) -> juce::String
    {
        const auto problem = groupNameProblem(source_.state(), name.toStdString());
        if (!problem.empty())
            return fromStd(problem); // el campo sigue abierto y dice qué falla
        RouteEntry created;
        created.kind = RouteEntry::Kind::NewGroup;
        const auto result = applyGoesTo(source_, channel_, created, name.trim().toStdString());
        if (result != CommandResult::Ok)
            report(result);
        return {};
    };
    levelEntry_.open(config);
    levelEntry_.toFront(false);
}

void ChainView::openLevelEntry(ChannelId bus)
{
    openLevelEntry(channel_, bus);
}

void ChainView::openLevelEntry(ChannelId emitter, ChannelId bus)
{
    if (!state_.valid)
        return;
    juce::String title;
    float current = 0.0f;
    if (!bus.isValid())
    {
        title = utf8("Fader de ") + fromStd(state_.name);
        current = column_.data().faderDb;
    }
    else
    {
        const auto rows = channelSendRows(source_.state(), emitter, showMode_);
        const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
        if (it == rows.end())
            return;
        if (it->locked)
        {
            say(fromStd(it->lockedReason), NoticeClass::CommandError);
            return;
        }
        title = emitter == channel_
                    ? utf8("Env\xc3\xado a ") + fromStd(it->busName)
                    : utf8("Env\xc3\xado de ") + fromStd(it->fromName) + utf8(" a ") + fromStd(it->busName);
        current = it->exists() ? it->gainDb : kMinDb;
    }
    levelEntryBus_ = bus;
    levelEntryEmitter_ = emitter;
    TextEntryPanel::Config config;
    config.title = title;
    config.summary = fromStd(levelEntryHelpText());
    config.nameLabel = utf8("Nivel (dB)");
    config.initialName = fromStd(formatDbText(static_cast<double>(current)));
    levelEntry_.setStyle(theme(), density());
    levelEntry_.setBounds(getLocalBounds());
    levelEntry_.onSubmit = [this](const juce::String& name, const juce::String&) -> juce::String
    {
        const auto value = parseLevelText(name.toStdString());
        if (!value)
            return fromStd(levelEntryHelpText()); // el campo sigue abierto y dice qué se espera
        if (!levelEntryBus_.isValid())
        {
            const auto r = source_.setTrimDb(channel_, *value);
            if (r != CommandResult::Ok && r != CommandResult::NoChange)
                report(r);
        }
        else
            applySendLevel(levelEntryEmitter_, levelEntryBus_, *value, true);
        return {};
    };
    levelEntry_.open(config);
    levelEntry_.toFront(false);
}

void ChainView::applyInputGain(float db)
{
    if (!state_.valid)
        return;
    const auto r = applyStageGain(source_, channel_, StageGain::Input, db);
    if (r != CommandResult::Ok && r != CommandResult::NoChange)
        report(r);
}

// WS-214: teclear la ganancia de entrada con el mismo panel de texto que el nivel del fader; admite «6», «+6,5»,
// «-2.5».
void ChainView::openGainEntry()
{
    if (!state_.valid || !column_.data().gainKnown)
        return;
    levelEntryBus_ = ChannelId{};
    TextEntryPanel::Config config;
    config.title = utf8("Ganancia de entrada de ") + fromStd(state_.name);
    config.summary = fromStd(stageGainEntryHelp());
    config.nameLabel = utf8("Ganancia (dB)");
    config.initialName = fromStd(formatStageGain(column_.data().inputGainDb));
    levelEntry_.setStyle(theme(), density());
    levelEntry_.setBounds(getLocalBounds());
    levelEntry_.onSubmit = [this](const juce::String& name, const juce::String&) -> juce::String
    {
        const auto value = parseStageGainText(name.toStdString());
        if (!value)
            return fromStd(stageGainEntryHelp()); // el campo sigue abierto y dice qué se espera
        applyInputGain(*value);
        return {};
    };
    levelEntry_.open(config);
    levelEntry_.toFront(false);
}

void ChainView::applySendLevel(ChannelId bus, float db, bool released)
{
    applySendLevel(channel_, bus, db, released);
}

void ChainView::applySendLevel(ChannelId emitter, ChannelId bus, float db, bool released)
{
    const auto rows = channelSendRows(source_.state(), emitter, showMode_);
    const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
    if (it == rows.end())
        return;
    if (it->exists())
    {
        // Mover el fader de un envío que existe cambia su nivel (vale con SHOW: mezcla, no routing).
        const auto r = source_.setSendLevel(emitter, it->send, db, it->mute);
        if (r != CommandResult::Ok && r != CommandResult::NoChange)
            report(r);
        return;
    }
    // Una fila sin envío está a −∞ y no existe en el motor: mientras se arrastra no se manda nada; al soltar se crea UN
    // envío post-fader con el nivel en el que se suelta (ADR-0013 decisión 2), sin pasar por 0 dB ni por cerrado.
    if (!released)
        return;
    if (rowPending(emitter, bus))
        return; // ya hay una creación en camino para este bus: no se manda otra (el nivel nuevo se ignora)
    if (it->locked)
    {
        clearRowPending(emitter, bus);
        say(fromStd(it->lockedReason), NoticeClass::CommandError);
        return;
    }
    if (db <= kMinDb + 0.05f)
    {
        clearRowPending(emitter, bus); // soltado en −∞: no hay nada que crear
        return;
    }
    const auto r = source_.addSend(emitter, SendTarget::toBus(bus), false, db, false);
    if (r != CommandResult::Ok)
        report(r);
    else
        markRowPending(emitter, bus, db); // con un motor real el envío llega con el delta: la fila conserva el nivel
}

void ChainView::toggleSendMute(ChannelId bus)
{
    toggleSendMute(channel_, bus);
}

void ChainView::toggleSendMute(ChannelId emitter, ChannelId bus)
{
    const auto rows = channelSendRows(source_.state(), emitter, showMode_);
    const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
    if (it == rows.end())
        return;
    if (!it->exists())
    {
        say(fromStd(it->locked ? it->lockedReason : sendNeedsFaderNotice()), NoticeClass::CommandError);
        return;
    }
    report(source_.setSendLevel(emitter, it->send, it->gainDb, !it->mute)); // vale con SHOW
}

void ChainView::toggleSendPreOf(ChannelId bus)
{
    toggleSendPreOf(channel_, bus);
}

void ChainView::toggleSendPreOf(ChannelId emitter, ChannelId bus)
{
    const auto rows = channelSendRows(source_.state(), emitter, showMode_);
    const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
    if (it == rows.end())
        return;
    if (!it->exists())
        say(fromStd(it->locked ? it->lockedReason : sendNeedsFaderNotice()), NoticeClass::CommandError);
    else if (showMode_)
        say(fromStd(routingShowReason()), NoticeClass::CommandError); // la toma es routing: con SHOW no cambia
    else
        report(source_.setSendPre(emitter, it->send, !it->pre));
}

void ChainView::removeSendOf(ChannelId bus)
{
    removeSendOf(channel_, bus);
}

void ChainView::removeSendOf(ChannelId emitter, ChannelId bus)
{
    const auto rows = channelSendRows(source_.state(), emitter, showMode_);
    const auto it = std::find_if(rows.begin(), rows.end(), [bus](const SendRow& r) { return r.bus == bus; });
    if (it == rows.end() || !it->exists())
        return;
    if (showMode_)
    {
        say(fromStd(routingShowReason()), NoticeClass::CommandError);
        return;
    }
    report(source_.removeSend(emitter, it->send), utf8("Env\xc3\xado quitado"));
}

void ChainView::removeKey(NodeId send)
{
    if (showMode_)
    {
        say(fromStd(routingShowReason()), NoticeClass::CommandError);
        return;
    }
    report(source_.removeSend(channel_, send), utf8("Key quitada"));
}

bool ChainView::tapPatchCell()
{
    if (!state_.valid || state_.isBus)
        return false;
    draft_.cancel();
    openPatchPicker();
    return overlayOpen_;
}

void ChainView::openPatchPicker()
{
    if (!state_.valid || state_.isBus)
        return;
    const auto choices = inputPatchChoices(source_.state(), channel_, showMode_);
    if (choices.empty())
    {
        say(utf8("No hay entradas que elegir: el dispositivo de audio no est\xc3\xa1 disponible"),
            NoticeClass::CommandError);
        return;
    }
    const NodeId input = makeNodeId(NodeSpace::ChannelInput, channel_.value);
    showOverlay(
        utf8("Entrada de ") + fromStd(state_.name), choices,
        [this, choices](const std::string& id)
        {
            closeOverlay();
            const auto it =
                std::find_if(choices.begin(), choices.end(), [&id](const ChoiceEntry& e) { return e.id == id; });
            if (it == choices.end())
                return;
            if (it->dimmed)
            {
                say(fromStd(it->reason), NoticeClass::CommandError); // el único aviso: por qué no se puede
                return;
            }
            const auto ports = inputPatchPorts(source_.state(), channel_, id);
            if (!ports)
                return;
            const auto change = inputWidthChange(source_.state(), channel_, *ports);
            if (change.notice.empty())
            {
                // Un solo aviso, y sólo si falla: cuando sale bien el selector ya dice la nueva entrada.
                report(source_.setChannelPatch(channel_, true, *ports));
                return;
            }
            // Pasa de mono a estéreo (o al revés): se avisa antes de qué plugins se reinician y se pide confirmar.
            const ChannelId channel = channel_;
            showOverlay(
                utf8("Cambiar la entrada"), {{"apply", "Cambiar y reiniciar los plugins", true, false, false}},
                [this, channel, ports = *ports](const std::string&)
                {
                    closeOverlay();
                    if (channel == channel_)
                        report(source_.setChannelPatch(channel, true, ports));
                },
                makeNodeId(NodeSpace::ChannelInput, channel_.value), fromStd(change.notice));
        },
        input, showMode_ ? fromStd(routingShowReason()) : juce::String());
}

bool ChainView::tapKeyCell(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || n->kind != ChainNodeKind::Plugin || !n->keyKnown)
        return false;
    draft_.cancel();
    openKeyPicker(n->plugin);
    return overlayOpen_;
}

void ChainView::openKeyPicker(PluginId plugin)
{
    const auto node = makeNodeId(NodeSpace::Plugin, plugin.value);
    const auto* n = state_.findNode(node);
    const auto entries = keySourceEntries(source_.state(), plugin, showMode_);
    if (n == nullptr || entries.empty())
        return;
    auto choices = keySourceChoices(entries);
    // El motivo de cada opción atenuada se dice al tocarla; con SHOW además va arriba, una vez, para toda la lista.
    showOverlay(
        utf8("Key desde: ") + fromStd(n->label), std::move(choices),
        [this, plugin, entries](const std::string& id)
        {
            closeOverlay();
            const auto it = std::find_if(entries.begin(), entries.end(),
                                         [&id](const KeySourceEntry& e) { return keySourceEntryId(e) == id; });
            if (it == entries.end())
                return;
            if (it->dimmed)
            {
                say(fromStd(it->reason), NoticeClass::CommandError); // el único aviso: por qué no se puede
                return;
            }
            // Un solo aviso, y sólo si falla: cuando sale bien la celda «KEY» ya dice el nuevo origen.
            report(applyKeySource(source_, plugin, it->channel));
        },
        node, showMode_ ? fromStd(keyShowReason()) : juce::String());
}

RemovePlan ChainView::removePlan() const
{
    return planChannelRemoval(source_.state(), channel_);
}

void ChainView::requestRemoveChannel()
{
    const auto plan = removePlan();
    if (!plan.allowed())
    {
        // En SHOW el motor responde "bloqueado" por el camino normal.
        if (plan.block == RemoveBlock::ShowMode)
            report(CommandResult::Locked);
        else
            say(fromStd(plan.blockReason), NoticeClass::CommandError);
        return;
    }
    if (!plan.needsConfirm)
    {
        confirmRemoval(true);
        return;
    }
    showOverlay(
        fromStd(plan.confirmTitle), removeConfirmEntries(plan),
        [this](const std::string& id)
        {
            closeOverlay();
            confirmRemoval(id == "remove-confirm");
        },
        NodeId{}, fromStd(plan.confirmDetail));
}

bool ChainView::confirmRemoval(bool remove)
{
    closeOverlay();
    if (!remove)
        return false;
    const auto plan = removePlan();
    if (!plan.allowed())
        return false;
    const ChannelId target = channel_;
    const ChannelId next = channelAfterRemoval(source_.state(), target);
    afterRemoval_ = next;
    const auto r = source_.removeChannel(target);
    if (r == CommandResult::Ok)
    {
        // Con el motor real la baja llega con el delta: mientras tanto la vista ya mira al canal vecino.
        if (next.isValid())
            setChannel(next);
        report(r, fromStd(plan.doneText));
        return true;
    }
    afterRemoval_ = ChannelId{};
    report(r);
    return false;
}

bool ChainView::chooseEntry(const std::string& id)
{
    if (!overlayOpen_)
        return false;
    const auto& entries = overlay_.entries();
    if (std::none_of(entries.begin(), entries.end(),
                     [&id](const ChoiceEntry& e) { return !e.separator && e.id == id; }))
        return false;
    if (overlayPick_)
    {
        const auto pick = overlayPick_; // el panel se cierra dentro de la acción
        pick(id);
    }
    return true;
}

void ChainView::perform(const std::string& id, NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr)
        return;
    if (id == "bypass")
        report(source_.setBypass(n->plugin, !n->bypass));
    else if (id == "remove-plugin")
        report(source_.removePlugin(n->plugin), utf8("Plugin quitado"));
    else if (id == "remove-sum")
        report(source_.removeHostNode(channel_, node), utf8("Uni\xc3\xb3n quitada"));
    else if (id == "remove-send")
    {
        // WS-217 (D1): un envío de `sends` se quita con `send.remove`; un nodo Send propio heredado (`nodes[]`) con
        // `routing.removeNode`, que además puentea su entrada a su destino.
        const bool ownNode = state_.findSend(node) == nullptr;
        report(ownNode ? source_.removeHostNode(channel_, node) : source_.removeSend(channel_, node),
               utf8("Env\xc3\xado quitado"));
    }
    else if (id == "parallel-with" || id == "plugin-after")
    {
        // WS-203: «+ Rama en paralelo» y «+ Plugin detrás»: se elige el plugin en la biblioteca y entra colocado con
        // una sola orden (el motor crea la unión). Sin motor de colocación (fuente sin biblioteca) no hay nada que
        // hacer.
        const auto from = endpointOf(state_, node);
        if (!from)
            return;
        PluginPlace place;
        place.kind = id == "parallel-with" ? PluginPlace::Kind::ParallelWith : PluginPlace::Kind::After;
        place.anchor = *from;
        addPluginNode(place);
    }
}

void ChainView::removeSelectedEdge()
{
    if (selectedEdge_ < 0 || selectedEdge_ >= static_cast<int>(state_.edges.size()))
        return;
    const auto edge = state_.edges[static_cast<std::size_t>(selectedEdge_)];
    if (edge.fixed)
    {
        say(utf8("Es un cable fijo del canal: no se puede quitar"), NoticeClass::CommandError);
        return;
    }
    const auto eps = endpointsOf(state_, edge);
    if (!eps)
    {
        say(utf8("No se puede quitar este cable"), NoticeClass::CommandError);
        return;
    }
    const auto r = source_.disconnect(channel_, eps->from, eps->to, eps->port);
    if (r == CommandResult::Ok)
        selectedEdge_ = -1;
    report(r, utf8("Cable quitado"));
}

void ChainView::returnToLinear()
{
    if (!state_.valid)
        return;
    if (!state_.freeForm)
    {
        say(utf8("El canal ya es una cadena lineal"), NoticeClass::CommandError);
        return;
    }
    if (!state_.canReturnToLinear)
    {
        say(utf8("No se puede volver a cadena: ") + fromStd(state_.shapeReason), NoticeClass::CommandError);
        return;
    }
    report(source_.toLinear(channel_), utf8("Canal en cadena lineal"));
}

void ChainView::addPluginNode(std::optional<PluginPlace> place)
{
    if (!state_.valid)
        return;
    if (!onRequestAddPlugin)
    {
        report(source_.addPlugin(channel_, "Plugin nuevo"), utf8("Plugin a\xc3\xb1"
                                                                 "adido"));
        return;
    }
    if (showMode_)
    {
        report(CommandResult::Locked);
        return;
    }
    pluginsBefore_.clear();
    for (const auto& nd : state_.nodes)
        if (nd.kind == ChainNodeKind::Plugin)
            pluginsBefore_.push_back(nd.id);
    awaitingPlugin_ = true;
    onRequestAddPlugin(channel_, place);
}

void ChainView::finishAddPlugin()
{
    // La fuente real aplica el cambio cuando llega el delta del motor: el plugin nuevo se selecciona en el primer
    // refresh() que lo vea (selectNewPlugin), no aquí.
    pluginArmed_ = awaitingPlugin_;
    refresh();
}

void ChainView::cancelAddPlugin()
{
    awaitingPlugin_ = false;
    pluginArmed_ = false;
    pluginsBefore_.clear();
}

bool ChainView::selectNewPlugin()
{
    if (!awaitingPlugin_ || !pluginArmed_)
        return false;
    for (const auto& nd : state_.nodes)
        if (nd.kind == ChainNodeKind::Plugin &&
            std::find(pluginsBefore_.begin(), pluginsBefore_.end(), nd.id) == pluginsBefore_.end())
        {
            selectedNode_ = nd.id;
            selectedEdge_ = -1;
            cancelAddPlugin();
            return true;
        }
    return false;
}

void ChainView::openPlugin(PluginId plugin)
{
    if (!onOpenPlugin)
    {
        say(utf8("La pantalla del plugin a\xc3\xban no est\xc3\xa1 conectada"), NoticeClass::CommandError);
        return;
    }
    onOpenPlugin(plugin);
}

void ChainView::toggleSendPre(NodeId send)
{
    const auto* s = state_.findSend(send);
    if (s == nullptr)
        return;
    report(source_.setSendPre(channel_, send, !s->pre),
           s->pre ? utf8("Env\xc3\xado post-fader") : utf8("Env\xc3\xado pre-fader"));
}

void ChainView::fitToScreen()
{
    if (!state_.valid)
        return;
    const int w = viewport_.getMaximumVisibleWidth();
    const int h = viewport_.getMaximumVisibleHeight();
    const auto fit = fitZoom(state_, density(), w, h, chainThumbs_); // WS-210: con módulos altos el alto cambia
    zoomLevel_ = fit.level;
    overviewZoom_ = fit.overview ? fit.zoom : 0.0;
    applyZoom();
    viewport_.setViewPosition(0, 0);
    if (!fit.fits)
        say(utf8("La cadena es mayor que la pantalla incluso a ") + zoomLabel(fit.zoom) +
                utf8(": despl\xc3\xa1zalo con el dedo"),
            NoticeClass::GestureHint);
    else if (fit.overview)
        say(utf8("Vista general (") + zoomLabel(fit.zoom) + utf8("): toca un nodo para volver a 100 %"),
            NoticeClass::GestureHint);
    else
        say(utf8("Cadena ajustada a la pantalla (") + zoomLabel(fit.zoom) + ")", NoticeClass::Confirmation);
}

void ChainView::setZoomLevel(int index)
{
    overviewZoom_ = 0.0;
    zoomLevel_ = std::clamp(index, 0, static_cast<int>(std::size(kZoomLevels)) - 1);
    applyZoom();
}

void ChainView::applyZoom()
{
    canvas_.setZoom(overviewZoom_ > 0.0 ? overviewZoom_ : kZoomLevels[zoomLevel_]);
    applyState();
    syncThumbnails(); // WS-210: otro zoom, otro ancho pintado y quizá otra vista (general <-> 100 %)
}

void ChainView::leaveOverview(NodeId focus)
{
    if (overviewZoom_ <= 0.0)
        return;
    setZoomLevel(0);
    selectNode(focus);
    if (const auto* box = canvas_.geometry().find(focus))
        viewport_.setViewPosition(std::max(0, box->rect.x + box->rect.w / 2 - viewport_.getMaximumVisibleWidth() / 2),
                                  std::max(0, box->rect.y + box->rect.h / 2 - viewport_.getMaximumVisibleHeight() / 2));
}

void ChainView::scrollTo(int x, int y)
{
    viewport_.setViewPosition(x, y);
}

// ---- WS-124: qué es cada nodo
// ---------------------------------------------------------------------------------------------------------------------

void ChainView::placeBubble(const juce::Rectangle<int>& anchor)
{
    const auto m = metricsFor(density());
    const int w = std::min(getWidth() - 2 * m.margin, 26 * m.fontHeight);
    const int pad = m.gap + 2;
    juce::AttributedString a;
    a.setJustification(juce::Justification::topLeft);
    a.append(bubbleText_, theme().uiFont(density()), theme().textSecondary());
    juce::TextLayout layout;
    layout.createLayout(a, static_cast<float>(std::max(w - 2 * pad, 1)));
    const int h = static_cast<int>(std::ceil(layout.getHeight())) + m.fontHeight + 2 + 2 * pad;
    const int x = std::clamp(anchor.getX(), m.margin, std::max(m.margin, getWidth() - w - m.margin));
    int y = anchor.getBottom() + m.gap;
    if (y + h > getHeight() - m.margin) // sin sitio debajo: encima del nodo
        y = std::max(bandsHeight() + m.gap, anchor.getY() - h - m.gap);
    bubbleRect_ = {x, y, w, h};
}

void ChainView::showNodeHelp(NodeId node)
{
    const auto* n = state_.findNode(node);
    if (n == nullptr || helpSheetOpen_ || overlayOpen_)
        return;
    const auto& help = helpForNode(*n, state_.isBus);
    bubbleTitle_ = fromStd(help.title);
    if (help.title != n->label && n->kind != ChainNodeKind::Plugin)
        bubbleTitle_ += utf8(" \xc2\xb7 ") + fromStd(n->label);
    bubbleText_ = fromStd(help.shortText) + "\n\n" + fromStd(help.longText);
    const auto* box = canvas_.geometry().find(node);
    placeBubble(box != nullptr
                    ? getLocalArea(&canvas_, juce::Rectangle<int>(box->rect.x, box->rect.y, box->rect.w, box->rect.h))
                    : juce::Rectangle<int>(0, bandsHeight(), 1, 1));
    bubbleVisible_ = true;
    bubbleSince_ = juce::Time::getMillisecondCounter();
    repaint();
}

void ChainView::showEdgeHelp(int edgeIndex)
{
    if (edgeIndex < 0 || edgeIndex >= static_cast<int>(state_.edges.size()) || helpSheetOpen_ || overlayOpen_)
        return;
    const auto& e = state_.edges[static_cast<std::size_t>(edgeIndex)];
    // WS-194: la misma explicación que el modo «?» (`edgeHoverText`: la primera línea es el título).
    const auto text = fromStd(edgeHoverText(state_, e));
    bubbleTitle_ = text.upToFirstOccurrenceOf("\n", false, false);
    bubbleText_ = text.fromFirstOccurrenceOf("\n", false, false);
    juce::Rectangle<int> anchor(0, bandsHeight(), 1, 1);
    if (const auto* to = canvas_.geometry().find(e.to))
        anchor = getLocalArea(&canvas_, juce::Rectangle<int>(to->rect.x, to->rect.y, to->rect.w, to->rect.h));
    placeBubble(anchor);
    bubbleVisible_ = true;
    bubbleSince_ = juce::Time::getMillisecondCounter();
    repaint();
}

void ChainView::dismissHelpBubble()
{
    if (!bubbleVisible_)
        return;
    bubbleVisible_ = false;
    repaint();
}

void ChainView::openHelpSheet()
{
    if (helpSheetOpen_)
        return;
    dismissHelpBubble();
    draft_.cancel();
    closeOverlay();
    helpSheetOpen_ = true;
    helpSheet_.setBounds(getLocalBounds());
    helpSheet_.setVisible(true);
    helpSheet_.toFront(true);
    repaint();
}

void ChainView::closeHelpSheet()
{
    if (!helpSheetOpen_)
        return;
    helpSheetOpen_ = false;
    helpSheet_.setVisible(false);
    repaint();
}
} // namespace backlinedsp::ui
