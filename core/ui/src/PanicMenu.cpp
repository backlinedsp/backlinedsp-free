#include "backlinedsp/ui/PanicMenu.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <vector>

namespace backlinedsp::ui
{
namespace
{
std::atomic<int> gLiveGuards{0};
class WindowGuard;
/// La guarda viva de cada ventana de menú (sólo hilo principal): evita ponerla dos veces y deja comprobar en pruebas
/// que una ventana la tiene y que se retira con ella.
std::map<const juce::Component*, WindowGuard*> gRegistered;
/// Destinos de PÁNICO vivos (sólo hilo principal), en orden de creación.
std::vector<PanicKeyTarget*> gTargets;
/// El destino del menú que `showMenuPanicSafe` está abriendo ahora mismo (sólo durante esa llamada: la ventana raíz
/// nace dentro de `showMenuAsync`).
juce::Component::SafePointer<juce::Component> gPendingAnchor;

PanicKeyTarget* targetAbove(const juce::Component* anchor)
{
    PanicKeyTarget* target = nullptr;
    for (auto* p = anchor; p != nullptr && target == nullptr; p = p->getParentComponent())
        target = dynamic_cast<PanicKeyTarget*>(const_cast<juce::Component*>(p));
    return target;
}

/// El atajo se atiende antes de que el menú pueda ejecutar el elemento resaltado: se cierra sin elegir nada.
bool servePanic(PanicKeyTarget* target, const juce::KeyPress& key)
{
    if (target == nullptr || !target->tryPanicShortcut(key))
        return false; // otra tecla: del menú
    juce::PopupMenu::dismissAllActiveMenus();
    return true;
}

/// Escucha de teclas de UNA ventana de menú (la raíz o un submenú). Nace en el mismo instante que la ventana (la
/// engancha `LookAndFeel::preparePopupMenuWindow`, que JUCE llama en el constructor de cada ventana de menú) y se borra
/// sola cuando JUCE destruye la ventana: no hay temporizador ni hueco entre el nacimiento de la ventana y la guarda.
class WindowGuard final : public juce::KeyListener, private juce::ComponentListener
{
public:
    WindowGuard(juce::Component& window, juce::Component* anchor) : window_(&window), anchor_(anchor)
    {
        ++gLiveGuards;
        gRegistered[&window] = this;
        window.addKeyListener(this);
        window.addComponentListener(this);
        live().push_back(this);
    }

    ~WindowGuard() override
    {
        std::erase(live(), this);
        if (auto it = gRegistered.find(window_); it != gRegistered.end() && it->second == this)
            gRegistered.erase(it);
        --gLiveGuards;
    }

    [[nodiscard]] static std::vector<WindowGuard*>& live()
    {
        static std::vector<WindowGuard*> guards;
        return guards;
    }

    [[nodiscard]] juce::Component* anchor() const
    {
        return anchor_.getComponent();
    }

    /// Quién atiende el pánico desde esta ventana: el destino por encima del componente que abrió el menú o, si no se
    /// sabe cuál es (barra de menús, submenús sin ancla), el de la ventana principal.
    [[nodiscard]] PanicKeyTarget* target() const
    {
        auto* target = targetAbove(anchor_.getComponent());
        return target != nullptr ? target : PanicKeyTarget::primary();
    }

    bool keyPressed(const juce::KeyPress& key, juce::Component*) override
    {
        return servePanic(target(), key);
    }

private:
    void componentBeingDeleted(juce::Component& component) override
    {
        // La ventana se destruye (JUCE lo hace de forma asíncrona tras cerrar el menú): la escucha se retira y la
        // guarda se va con ella.
        component.removeKeyListener(this);
        component.removeComponentListener(this);
        delete this;
    }

    const juce::Component* window_; ///< sólo como clave del registro (nunca se desreferencia fuera de los avisos)
    juce::Component::SafePointer<juce::Component> anchor_;
};

[[nodiscard]] bool hasGuard(const juce::Component* window)
{
    return gRegistered.find(window) != gRegistered.end();
}
} // namespace

PanicKeyTarget::PanicKeyTarget()
{
    gTargets.push_back(this);
}

PanicKeyTarget::~PanicKeyTarget()
{
    std::erase(gTargets, this);
}

PanicKeyTarget* PanicKeyTarget::primary() noexcept
{
    for (auto it = gTargets.rbegin(); it != gTargets.rend(); ++it)
        if (auto* component = dynamic_cast<juce::Component*>(*it); component != nullptr && component->isShowing())
            return *it;
    return gTargets.empty() ? nullptr : gTargets.back();
}

bool menuPanicKey(juce::Component* anchor, const juce::KeyPress& key)
{
    return servePanic(targetAbove(anchor), key);
}

PanicDefaultLookAndFeel::PanicDefaultLookAndFeel()
{
    juce::LookAndFeel::setDefaultLookAndFeel(this);
}

PanicDefaultLookAndFeel::~PanicDefaultLookAndFeel()
{
    if (&juce::LookAndFeel::getDefaultLookAndFeel() == this)
        juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
}

void PanicDefaultLookAndFeel::preparePopupMenuWindow(juce::Component& newWindow)
{
    detail::guardNewMenuWindow(newWindow);
}

namespace detail
{
void guardNewMenuWindow(juce::Component& window)
{
    if (hasGuard(&window))
        return;
    juce::Component* anchor = gPendingAnchor.getComponent();
    if (anchor == nullptr && !WindowGuard::live().empty())
        anchor = WindowGuard::live().back()->anchor(); // un submenú hereda el destino del menú que lo abrió
    new WindowGuard(window, anchor);                   // se borra sola con la ventana
}

bool installMenuGuard(juce::Component& anchor, std::vector<juce::Component*> modalBefore)
{
    // Red de seguridad para una ventana de menú que no pasó por el LookAndFeel con la guarda (ninguna en este
    // repositorio): se engancha aquí lo que siga sin guarda.
    bool any = false;
    for (int i = 0; i < juce::Component::getNumCurrentlyModalComponents(); ++i)
    {
        auto* c = juce::Component::getCurrentlyModalComponent(i);
        if (c == nullptr || std::find(modalBefore.begin(), modalBefore.end(), c) != modalBefore.end())
            continue;
        any = true;
        if (!hasGuard(c))
            new WindowGuard(*c, &anchor);
    }
    return any;
}

int liveMenuGuards() noexcept
{
    return gLiveGuards.load();
}

int guardListenersOn(const juce::Component* component) noexcept
{
    return gRegistered.find(component) == gRegistered.end() ? 0 : 1;
}

PanicKeyTarget* guardTargetFor(const juce::Component* window) noexcept
{
    const auto it = gRegistered.find(window);
    return it == gRegistered.end() ? nullptr : it->second->target();
}
} // namespace detail

void showMenuPanicSafe(juce::PopupMenu menu, const juce::PopupMenu::Options& options, std::function<void(int)> callback)
{
    std::vector<juce::Component*> before;
    for (int i = 0; i < juce::Component::getNumCurrentlyModalComponents(); ++i)
        before.push_back(juce::Component::getCurrentlyModalComponent(i));

    // La ventana raíz nace dentro de `showMenuAsync` y recibe su guarda en ese instante (LookAndFeel); aquí sólo se le
    // dice a quién pertenece.
    gPendingAnchor = options.getTargetComponent();
    if (callback)
        menu.showMenuAsync(options, std::move(callback));
    else
        menu.showMenuAsync(options);
    gPendingAnchor = nullptr;

    if (auto* anchor = options.getTargetComponent())
        detail::installMenuGuard(*anchor, std::move(before));
}
} // namespace backlinedsp::ui
