#pragma once

#include "backlinedsp/ui/MiniPanel.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <functional>
#include <map>
#include <vector>

namespace backlinedsp::ui
{
/// `ParamView` del motor a la barra del mini-panel: nombre sin grupo, texto del plugin (o porcentaje / Sí-No si no lo
/// trae), tipo por pasos (1 paso = booleano, de 2 a 3 = lista de hasta 4 opciones). Pura.
[[nodiscard]] ParamModel makeParamModel(const ParamView& param, bool available);

/// Mini-panel conectado a un plugin real (WS-073). Los parámetros son los clave que decide la tira; cada cambio sale
/// por `IRackSource::setParam` y cada arrastre por `paramGesture` (Begin / End). Mientras se arrastra, los cambios se
/// coalescen y salen como mucho cada `kFlushMs` con el último valor; al soltar se envía el último pendiente y luego el
/// fin del gesto. Un doble toque devuelve el valor por defecto (lo resuelve `ParamBar`). Las barras que se arrastran no
/// se pisan con el estado que llega del motor. Vale en SHOW (los parámetros son continuos). @thread main
class MiniPanelView : public MiniPanel, private juce::Timer
{
public:
    static constexpr int kFlushMs = 16;

    explicit MiniPanelView(IRackSource& source);
    ~MiniPanelView() override;

    /// Enlaza el panel con un plugin y sus `k` primeros parámetros clave. Reconstruye las barras sólo si cambió el
    /// conjunto; si no, actualiza valores.
    void bind(PluginId plugin, const std::vector<ParamId>& keyIds, int k);
    /// Relee `pluginDetail` y actualiza las barras que no se arrastran (llega con `RackChange::plugins`).
    void refresh();
    [[nodiscard]] PluginId plugin() const noexcept
    {
        return plugin_;
    }
    [[nodiscard]] const std::vector<ParamId>& shownIds() const noexcept
    {
        return shown_;
    }
    /// Envía ahora lo pendiente (también lo hace el temporizador).
    void flush();
    /// WS-209 (a): el usuario movió un parámetro de este panel (para recordar el último plugin tocado).
    std::function<void()> onTouched;
    /// Pruebas: cuántas órdenes `setParam` salieron por esta vista.
    [[nodiscard]] int sentCount() const noexcept
    {
        return sent_;
    }

private:
    void timerCallback() override;
    void changed(int index, float norm);
    void gesture(int index, bool begin);
    [[nodiscard]] ParamAddress address(int index) const;

    IRackSource& source_;
    PluginId plugin_;
    std::vector<ParamId> keys_;  ///< lo pedido
    std::vector<ParamId> shown_; ///< lo que existe y se enseña, en orden
    int k_ = 0;
    std::map<int, float> pending_;
    int sent_ = 0;
};
} // namespace backlinedsp::ui
