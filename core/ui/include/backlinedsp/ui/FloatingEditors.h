#pragma once

// WS-113: ventanas flotantes de editor (estilo LiveProfessor). Cada una es la ventana nativa del motor con marco del
// SO, a tamaño natural, que persiste al volver al Rack o al cambiar de modo. Esta clase lleva el registro (tope de 8),
// recuerda la posición por plugin en `ui-prefs.json`, oculta las ventanas al minimizar la app y las muestra al
// restaurarla, y detecta que el usuario cerró una con el botón de su marco. Sólo habla con `IRackSource`
// (`editor.open|show|hide|close`); nunca toca el hilo de audio. @thread main

#include "backlinedsp/ui/EditorOwnership.h"
#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/LayerAvoidLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackState.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace backlinedsp::ui
{
class FloatingEditors
{
public:
    explicit FloatingEditors(IRackSource& source);
    ~FloatingEditors();
    FloatingEditors(const FloatingEditors&) = delete;
    FloatingEditors& operator=(const FloatingEditors&) = delete;

    enum class OpenResult : std::uint8_t
    {
        Opened,   ///< se abrió una ventana nueva
        Brought,  ///< ya estaba abierta: se trae al frente
        Limit,    ///< tope de ventanas (aviso con `onStatus`)
        NotFound, ///< el plugin no existe
        NoEditor, ///< el plugin no tiene editor propio
        Rejected  ///< el motor rechazó la orden
    };

    /// WS-123: dueño de las ventanas y mitigación «soltar y recuperar» (nullptr = sin dueño, como antes de WS-123).
    /// Con dueño, `editor.open`/`editor.show` de una ventana oculta llevan `ownerWindow`, y al minimizar la app sólo se
    /// ocultan las que NO tienen a la app como dueña publicada (el SO oculta las otras con ella). Lo posee quien llama
    /// y debe sobrevivir a esta clase.
    void setOwnership(EditorOwnership* ownership);
    /// Preferencias donde se recuerda la posición (nullptr = sin memoria). Lo posee quien llama.
    void setUiPrefs(UiPrefs* prefs) noexcept
    {
        prefs_ = prefs;
    }
    /// Pruebas y capturas: ninguna orden pide el primer plano aunque nazca de un toque.
    void setForegroundRequests(bool allowed) noexcept
    {
        foregroundRequests_ = allowed;
    }
    /// Sólo pruebas: índice de `display` que se envía (el motor de prueba tiene pantallas virtuales).
    void setDisplayOverride(int display) noexcept
    {
        displayOverride_ = display;
    }
    /// Sólo pruebas: áreas donde colocar las ventanas nuevas en vez de las pantallas reales (para que una ventana de
    /// prueba nunca caiga dentro del escritorio real).
    void setAreasOverride(std::vector<FloatRect> areas)
    {
        areasOverride_ = std::move(areas);
    }

    /// Lo que se enviaría con `editor.open` para la ventana flotante de ese plugin: marco nativo, tamaño natural
    /// (`width`/`height` 0), `fit: none` y la posición recordada o en cascada. Las pruebas con ventanas reales lo
    /// comprueban antes de abrir (regla de ventanas: nunca sobre el escritorio real).
    [[nodiscard]] EditorPlacement placementFor(PluginId plugin) const;
    /// «Flotante»: abre el editor como ventana con marco nativo a su tamaño natural (o lo trae al frente si ya lo
    /// está). `fromTouch`: nació de un toque (sólo entonces se pide el primer plano).
    OpenResult open(PluginId plugin, bool fromTouch);
    /// Cierra la ventana flotante de ese plugin (`editor.close`, recuerda su posición). false si no era flotante.
    bool close(PluginId plugin);
    /// WS-155: el ojo del Rack y de la Cadena. Abierta -> la cierra; cerrada -> la abre por el mismo camino que
    /// «Flotante» (`open`: misma posición recordada, mismas guardas de primer plano y de capas). No cambia modo ni
    /// selección: sólo habla con el motor por `IRackSource`.
    enum class ToggleResult : std::uint8_t
    {
        Opened, ///< se abrió la ventana
        Closed, ///< se cerró la ventana
        Refused ///< no cambió nada (sin editor, tope de ventanas, rechazo del motor, plugin que no existe)
    };
    ToggleResult toggle(PluginId plugin, bool fromTouch);
    /// «Cerrar todas las ventanas»: devuelve cuántas cerró.
    int closeAll();
    [[nodiscard]] bool contains(PluginId plugin) const
    {
        return set_.contains(plugin);
    }
    [[nodiscard]] std::size_t count() const noexcept
    {
        return set_.size();
    }
    [[nodiscard]] const FloatingSet& set() const noexcept
    {
        return set_;
    }

    /// Lee el estado: quita las que el usuario cerró o cuyo plugin ya no existe, guarda las posiciones nuevas y escribe
    /// `ui-prefs.json` si hubo cambios (como mucho cada segundo; `force` lo hace ya).
    void refresh(bool force = false);
    /// La ventana de la app se minimizó (true) o restauró (false): oculta o vuelve a mostrar las flotantes.
    void windowMinimised(bool minimised);
    [[nodiscard]] bool minimised() const noexcept
    {
        return minimised_;
    }
    /// WS-128: una capa de la app que cubre (Ajustes, paleta, emparejado, diálogo de cierre) se dibuja en `layer`
    /// (coordenadas de pantalla; `nullopt` = ninguna). Las flotantes visibles cuya ventana la solapa reciben
    /// `editor.hide` (nunca `editor.close`) y vuelven con `editor.show` al cerrarse la capa o cuando ya no la solapan;
    /// las que no la solapan no cambian. Vale igual con ventana owned: la capa es de la app y la flotante, del motor.
    void setCover(const std::optional<juce::Rectangle<int>>& layer);
    /// Flotantes ocultas ahora por una capa.
    [[nodiscard]] std::size_t hiddenByCoverCount() const noexcept
    {
        return hiddenByCover_.size();
    }
    /// WS-179 (b), F4: zonas de la ventana principal que ninguna flotante puede tapar (PÁNICO, SHOW y los botones de
    /// cue de la barra), en coordenadas de pantalla. Las lee `placementFor` y las vigila `refresh` (a 4 Hz): una
    /// flotante que las solape, porque se colocó, se arrastró o se redimensionó ahí, o porque la ventana principal se
    /// movió o cambió de tamaño, se recoloca con `editor.show {bounds}` (nunca se oculta ni se cierra) y se avisa una
    /// vez por episodio.
    void setProtectedZones(std::vector<juce::Rectangle<int>> zones);
    /// Quien conoce la ventana principal (RackView) da las zonas en cada consulta: siempre frescas, aunque la ventana
    /// se haya movido desde el último refresco. Sin proveedor valen las de `setProtectedZones`.
    std::function<std::vector<juce::Rectangle<int>>()> protectedZonesProvider;
    [[nodiscard]] std::vector<juce::Rectangle<int>> currentZones() const
    {
        return protectedZonesProvider ? protectedZonesProvider() : protectedZones_;
    }
    [[nodiscard]] const std::vector<juce::Rectangle<int>>& protectedZones() const noexcept
    {
        return protectedZones_;
    }
    /// Sólo pruebas: reloj en milisegundos de la vigilancia de las zonas protegidas (nullptr = el de JUCE).
    void setClockForTests(std::function<juce::uint32()> clock)
    {
        clock_ = std::move(clock);
    }
    /// WS-179 (b), ronda 4: el estado visible se deriva del HECHO, no del remedio. En cada refresco, toda ventana a la
    /// vista cuya caja publicada por el motor solapa PÁNICO, SHOW, ‹ ›, el bloque de cue o su holgura cuenta como
    /// «sobre PÁNICO»
    /// (`isPanicOver`) y se avisa de forma fija (aviso de la barra + ojo rojo), funcione o no la recolocación o el
    /// `editor.hide`. Los remedios son acotados: hasta 3 recolocaciones por episodio y después hasta 3 `editor.hide`
    /// espaciados 5 s, sin superar las 2 ventanas ocultas que conserva el motor (la tercera cerraría otra).
    /// `isPanicHidden` es sólo «el motor confirmó `Hidden`». Ninguna orden se repite en cada sondeo.
    [[nodiscard]] std::size_t panicHiddenCount() const noexcept
    {
        return set_.panicHiddenCount();
    }
    [[nodiscard]] bool isPanicHidden(PluginId plugin) const
    {
        return set_.panicHidden(plugin);
    }
    [[nodiscard]] bool isPanicOver(PluginId plugin) const
    {
        return set_.panicOver(plugin);
    }
    /// Ventanas con el problema (a la vista sobre los controles, u ocultas por ello).
    [[nodiscard]] std::size_t panicProblemCount() const noexcept
    {
        return set_.panicOverIds().size() + set_.panicHiddenCount();
    }
    /// Texto del aviso fijo de la barra. Primero las que están sobre los controles: «Ventana de «X» sobre PÁNICO:
    /// muévela»; después las ocultas: «Ventana de «X» oculta: tapaba PÁNICO»; «(y N más)» si hay varias. Vacío si no
    /// hay problema.
    [[nodiscard]] juce::String panicHiddenText() const;
    /// El mismo aviso en dos formas: la completa («Ventana de «X» sobre PÁNICO: muévela») y la breve para cuando no
    /// cabe (««X» sobre PÁNICO: muévela»). Con varias ventanas las dos son iguales. Cada forma es una clave del
    /// catálogo: nadie recorta el texto traducido (WS-305).
    struct PanicHiddenText
    {
        juce::String full;
        juce::String brief;
    };
    [[nodiscard]] PanicHiddenText panicHiddenTexts() const;
    /// Un toque en el ojo rojo (o en el aviso). Oculta: busca un sitio libre y la muestra ahí, sin primer plano. A la
    /// vista sobre los controles: la aparta, o la oculta si no hay sitio y el motor tiene hueco para otra oculta. false
    /// si no se pudo (se avisa) o la ventana no tenía el problema.
    bool recoverPanicHidden(PluginId plugin);
    /// Cuántas veces se ha recolocado una flotante por solapar una zona protegida (diagnóstico y pruebas).
    [[nodiscard]] int avoidMoves() const noexcept
    {
        return avoidMoves_;
    }
    /// Posición recordada del plugin (si hay preferencias y clave).
    [[nodiscard]] std::optional<SavedWindow> savedPosition(PluginId plugin) const;

    std::function<void()> onChanged; ///< cambió el conjunto de ventanas abiertas
    std::function<void(const juce::String&, NoticeClass)>
        onStatus; ///< mensaje para el usuario con su clase (WS-253 a): tope y rechazo = motivo; ventana movida o
                  ///< cerrada por el motor = suceso
    std::function<void(CommandResult)> onResult; ///< resultado de cada orden enviada

private:
    struct Entry
    {
        PluginId plugin;
        bool seenVisible = false;
        juce::uint32 openedMs = 0;
    };
    Entry* entryOf(PluginId plugin);
    class OwnerListener;
    friend class OwnerListener;
    [[nodiscard]] EditorFocus ownedFocus(bool bringToFront = false) const;
    bool reopenOwned(PluginId plugin);
    void remember(PluginId plugin);
    void changed();
    [[nodiscard]] std::vector<FloatRect> areas() const;
    [[nodiscard]] int displayFor(const FloatRect& where) const;
    [[nodiscard]] IRect areaContaining(const IRect& box) const;
    void enforceProtected();
    bool tryHide(PluginId plugin, const IRect& box, bool manual);
    void syncPanicState();
    [[nodiscard]] int engineHiddenCount(PluginId except) const;
    [[nodiscard]] juce::uint32 nowMs() const;
    [[nodiscard]] std::vector<IRect> zoneRects() const;
    [[nodiscard]] juce::String labelOf(PluginId plugin) const;

    IRackSource& source_;
    EditorOwnership* ownership_ = nullptr;
    std::unique_ptr<OwnerListener> ownerListener_;
    UiPrefs* prefs_ = nullptr;
    FloatingSet set_;
    std::vector<Entry> entries_;
    std::set<std::uint32_t> hiddenByMinimise_;
    std::map<std::uint32_t, juce::uint32> restoring_; ///< WS-128: `editor.show` enviado, aún sin ver la ventana visible
    std::map<std::uint32_t, IRect> hiddenByCover_;    ///< WS-128: id -> bounds que tenía al ocultarla
    bool minimised_ = false;
    std::string sessionId_; ///< la sesión de la que son las ventanas (otra sesión las descarta)
    bool foregroundRequests_ = true;
    bool dirty_ = false;
    juce::uint32 lastChangeMs_ = 0;
    int displayOverride_ = -1;
    std::vector<FloatRect> areasOverride_;
    std::vector<juce::Rectangle<int>> protectedZones_; ///< WS-179 (b): PÁNICO, SHOW y cues, en pantalla
    struct AvoidRecord
    {
        IRect from;          ///< dónde estaba cuando se mandó mover
        juce::uint32 ms = 0; ///< cuándo
        int tries = 0;       ///< órdenes de recolocación de este episodio (se pone a 0 al quedar libre)
    };
    struct Sighting
    {
        IRect box;                ///< la caja solapada que se vio
        juce::uint32 firstMs = 0; ///< desde cuándo se ve igual
    };
    std::map<std::uint32_t, AvoidRecord> avoided_; ///< última recolocación: no se repite mientras el motor no responde
    std::map<std::uint32_t, Sighting> seen_;       ///< caja solapada vista y desde cuándo (espera a que se asiente)
    std::set<std::uint32_t> avoidWarned_;          ///< ya se avisó de este episodio (se limpia al quedar libre)
    struct HideMark
    {
        IRect box;               ///< la caja (con su tamaño) con la que se ocultó o se va a recuperar
        juce::uint32 ms = 0;     ///< cuándo se ordenó
        bool recovering = false; ///< `editor.show` de recuperación enviado; falta ver `Visible`
    };
    std::map<std::uint32_t, HideMark>
        hideMark_; ///< ventanas que ocultamos nosotros (o recuperamos): no son «cerradas por el usuario»
    struct HideTrack
    {
        int attempts = 0;
        juce::uint32 lastMs = 0;
    };
    std::map<std::uint32_t, HideTrack> hideTrack_; ///< `editor.hide` enviados en este episodio (tope y espaciado)
    int avoidMoves_ = 0;
    std::function<juce::uint32()> clock_;
};
} // namespace backlinedsp::ui
