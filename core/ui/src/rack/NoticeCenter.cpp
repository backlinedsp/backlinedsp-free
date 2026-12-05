#include "backlinedsp/ui/rack/NoticeCenter.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
bool sameContent(const CenterNotice& a, const CenterNotice& b)
{
    return a.rank == b.rank && a.warning == b.warning && a.text == b.text && a.action == b.action &&
           a.actionEnabled == b.actionEnabled && a.affectsSound == b.affectsSound &&
           a.sessionScoped == b.sessionScoped && a.active == b.active;
}
} // namespace

bool NoticeCenter::upsert(CenterNotice notice, std::int64_t nowMs)
{
    for (auto& n : items_)
        if (n.key == notice.key)
        {
            if (sameContent(n, notice))
                return false; // nada nuevo: ni vuelve a ser «sin ver» ni cambia su hora
            // Sólo el texto, la vigencia o el aspecto de fallo hacen que el aviso sea otro; el botón atenuado o el
            // rango no (siguen siendo el mismo aviso, ya visto o no).
            const bool another = n.text != notice.text || n.affectsSound != notice.affectsSound ||
                                 (n.active != notice.active && notice.active);
            notice.seen = another ? false : n.seen;
            notice.atMs = another ? nowMs : n.atMs;
            n = std::move(notice);
            return true;
        }
    notice.seen = false;
    notice.atMs = nowMs;
    items_.push_back(std::move(notice));
    trim();
    return true;
}

bool NoticeCenter::remove(const std::string& key)
{
    const auto before = items_.size();
    std::erase_if(items_, [&](const CenterNotice& n) { return n.key == key; });
    return items_.size() != before;
}

bool NoticeCenter::resolve(const std::string& key)
{
    for (auto& n : items_)
        if (n.key == key)
        {
            if (!n.active)
                return false;
            n.active = false;
            return true;
        }
    return false;
}

bool NoticeCenter::markAllSeen()
{
    bool changed = false;
    for (auto& n : items_)
        if (!n.seen)
        {
            n.seen = true;
            changed = true;
        }
    return changed;
}

bool NoticeCenter::clearSession(std::int64_t keepAfterMs)
{
    const auto before = items_.size();
    // Sólo los avisos del motor («engine.notice.<código>») pueden adelantarse al estado; el resto se va siempre.
    // WS-258: la marca de un aviso que llega después del refresco anterior es SIEMPRE mayor que la de ese refresco
    // (reloj lógico de `AppShell::centerPut`), así que `>` basta aunque lleguen en el mismo milisegundo.
    std::erase_if(items_, [keepAfterMs](const CenterNotice& n)
                  { return n.sessionScoped && !(n.key.rfind("engine.notice.", 0) == 0 && n.atMs > keepAfterMs); });
    return items_.size() != before;
}

bool NoticeCenter::contains(const std::string& key) const
{
    return find(key) != nullptr;
}

const CenterNotice* NoticeCenter::find(const std::string& key) const
{
    for (const auto& n : items_)
        if (n.key == key)
            return &n;
    return nullptr;
}

int NoticeCenter::unseenCount() const
{
    return static_cast<int>(std::count_if(items_.begin(), items_.end(), [](const CenterNotice& n) { return !n.seen; }));
}

bool NoticeCenter::hasActiveFailure() const
{
    return std::any_of(items_.begin(), items_.end(), [](const CenterNotice& n) { return n.affectsSound && n.active; });
}

AlertsState NoticeCenter::state() const
{
    AlertsState s;
    for (const auto& n : items_)
        if (!n.seen || (n.affectsSound && n.active))
            ++s.count;
    s.look = hasActiveFailure() ? AlertsLook::Red : (unseenCount() > 0 ? AlertsLook::Amber : AlertsLook::Off);
    return s;
}

std::vector<const CenterNotice*> NoticeCenter::listOrder() const
{
    std::vector<const CenterNotice*> out;
    for (auto it = items_.rbegin(); it != items_.rend(); ++it) // lo más reciente primero
        out.push_back(&*it);
    std::stable_sort(out.begin(), out.end(), [](const CenterNotice* a, const CenterNotice* b)
                     { return (a->affectsSound && a->active) > (b->affectsSound && b->active); });
    return out;
}

void NoticeCenter::trim()
{
    while (items_.size() > kMaxEntries)
    {
        // La más antigua que no sea un fallo vigente; si todas lo son, la más antigua sin más.
        auto it = std::find_if(items_.begin(), items_.end(),
                               [](const CenterNotice& n) { return !(n.affectsSound && n.active); });
        if (it == items_.end())
            it = items_.begin();
        items_.erase(it);
    }
}
} // namespace backlinedsp::ui
