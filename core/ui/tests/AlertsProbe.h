#pragma once

// WS-253 (a): ayudas de prueba para los tests que antes miraban los avisos flotantes.
//  · `AlertsProbe` mira la lista de avisos de una `AppShell` con el mismo vocabulario que tenía la franja de avisos que
//    desapareció (`count`, `queue().items()`, `actionButton`, ...): cada entrada de la lista es una fila. Los botones
//    de acción son los de las filas de la lista (se abre al pedirlos, como haría un toque en el indicador «Avisos»).
//  · `rackNotices` mira lo que el Rack ha producido para el usuario: `count()` y `queue().items()` son los MOTIVOS que
//    salieron en la línea de motivo (lo que antes era un aviso flotante visible); `confirmed()` y `confirmations()` son
//    las confirmaciones que ya no se muestran («Canal en mute», «Cable creado»…), para los tests que afirman «no se
//    muestra».
// No son código de producción: sólo viven en los tests.

#include "backlinedsp/ui/AppShell.h"

#include <string>
#include <vector>

namespace backlinedsp::ui::alertsprobe
{
class AlertsProbe
{
public:
    struct Item
    {
        std::string key, text, action;
        FloatNoticeKind kind = FloatNoticeKind::Warning;
        bool sticky = true;
        bool affectsSound = false;
        bool active = true;
    };
    class Queue
    {
    public:
        explicit Queue(const std::vector<Item>& items) : items_(items)
        {
        }
        [[nodiscard]] const std::vector<Item>& items() const noexcept
        {
            return items_;
        }

    private:
        const std::vector<Item>& items_;
    };

    explicit AlertsProbe(AppShell& shell) : shell_(shell)
    {
    }
    /// Entradas de la lista, en el orden en que se ven (los fallos vigentes primero, luego lo más reciente).
    [[nodiscard]] int count() const
    {
        return static_cast<int>(shell_.noticeCenter().size());
    }
    [[nodiscard]] Queue queue()
    {
        items_.clear();
        for (const auto* n : shell_.noticeCenter().listOrder())
        {
            Item item;
            item.key = n->key;
            item.text = n->text;
            item.action = n->action;
            item.kind = n->warning ? FloatNoticeKind::Warning : FloatNoticeKind::Info;
            item.affectsSound = n->affectsSound;
            item.active = n->active;
            items_.push_back(std::move(item));
        }
        return Queue(items_);
    }
    /// La fila `index` de la lista de avisos (la abre si no estaba abierta).
    IconButton* actionButton(int index)
    {
        if (!shell_.alertListOpen())
            shell_.openAlertList();
        return shell_.alertsList().actionButton(index);
    }
    [[nodiscard]] AlertsState state() const
    {
        return shell_.noticeCenter().state();
    }
    /// Posición de la entrada `key` en la lista tal y como se ve (-1 si no está).
    [[nodiscard]] int indexOf(const std::string& key) const
    {
        int i = 0;
        for (const auto* n : shell_.noticeCenter().listOrder())
        {
            if (n->key == key)
                return i;
            ++i;
        }
        return -1;
    }
    [[nodiscard]] bool has(const std::string& key) const
    {
        return shell_.noticeCenter().contains(key);
    }
    /// Texto de la entrada `key` (vacío si no está).
    [[nodiscard]] std::string textOf(const std::string& key) const
    {
        const auto* n = shell_.noticeCenter().find(key);
        return n != nullptr ? n->text : std::string{};
    }
    /// El botón de acción de la fila de `key` (abre la lista si no estaba abierta); nullptr si no hay fila o no lleva
    /// botón.
    IconButton* actionOf(const std::string& key)
    {
        const int i = indexOf(key);
        return i < 0 ? nullptr : actionButton(i);
    }

private:
    AppShell& shell_;
    std::vector<Item> items_;
};

/// Lo que el Rack ha producido para el usuario (motivos mostrados y confirmaciones descartadas).
class RackNotices
{
public:
    struct Queue
    {
        const std::vector<RackView::NoticeRecord>& records;
        [[nodiscard]] const std::vector<RackView::NoticeRecord>& items() const noexcept
        {
            return records;
        }
    };
    explicit RackNotices(RackView& rack) : rack_(rack)
    {
    }
    /// Motivos que han SALIDO en la línea de motivo (un motivo repetido mientras sigue a la vista no cuenta).
    [[nodiscard]] int count() const
    {
        return static_cast<int>(shown().size());
    }
    [[nodiscard]] Queue queue()
    {
        shownCache_ = shown();
        return {shownCache_};
    }
    /// Confirmaciones descartadas (no se muestran en ningún sitio).
    [[nodiscard]] int confirmed() const
    {
        int n = 0;
        for (const auto& r : rack_.noticeTrace())
            n += r.shown ? 0 : 1;
        return n;
    }
    [[nodiscard]] std::vector<RackView::NoticeRecord> confirmations() const
    {
        std::vector<RackView::NoticeRecord> out;
        for (const auto& r : rack_.noticeTrace())
            if (!r.shown)
                out.push_back(r);
        return out;
    }
    /// Texto de la última confirmación descartada (vacío si no hubo).
    [[nodiscard]] std::string lastConfirmed() const
    {
        const auto c = confirmations();
        return c.empty() ? std::string{} : c.back().text;
    }
    /// Texto de lo último que produjo el Rack para el usuario, se haya mostrado o no (vacío si no hubo nada).
    [[nodiscard]] std::string lastAny() const
    {
        return rack_.noticeTrace().empty() ? std::string{} : rack_.noticeTrace().back().text;
    }
    /// ¿Lo último que produjo el Rack salió en la línea de motivo? (false = una confirmación descartada).
    [[nodiscard]] bool lastWasShown() const
    {
        return !rack_.noticeTrace().empty() && rack_.noticeTrace().back().shown;
    }
    /// Texto del último motivo mostrado (vacío si no hubo).
    [[nodiscard]] std::string lastShown() const
    {
        const auto s = shown();
        return s.empty() ? std::string{} : s.back().text;
    }

private:
    [[nodiscard]] std::vector<RackView::NoticeRecord> shown() const
    {
        std::vector<RackView::NoticeRecord> out;
        for (const auto& r : rack_.noticeTrace())
            if (r.shown)
                out.push_back(r);
        return out;
    }
    RackView& rack_;
    std::vector<RackView::NoticeRecord> shownCache_;
};

inline RackNotices rackNotices(RackView& rack)
{
    return RackNotices(rack);
}
} // namespace backlinedsp::ui::alertsprobe
