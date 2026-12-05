#pragma once

// WS-153 (fase c): panel de cortes de audio. Es una capa hija del Rack (como `HelpLayer`), no una ventana de
// escritorio: una cortina que cubre la ventana y, anclada bajo el contador de la barra, una tarjeta con el resumen, el
// desglose por causa, el último corte, lo que no cuenta, el consejo según causa y dispositivo, el historial y los
// botones «Poner a cero», «Exportar informe» y «Copiar» (especificación WS-159 §2). Se usa con el dedo (objetivos de 44
// px en Normal y 56 px en Táctil), se cierra con Esc o tocando fuera y nunca tapa a PÁNICO (ni al propio contador ni a
// «?»): esos componentes siguen recibiendo los toques. El panel no habla con el motor: quien lo aloja (RackView) le da
// el estado y recoge las órdenes por callbacks. WS-190 (b), enchufe de la interfaz (ADR-0015, I1): las pestañas son una
// LISTA. «Cortes» es de core y va siempre la primera; las demás las aportan las extensiones (`CortesTabSpec`, que
// resuelve RackView desde el `ExtensionRegistry`). Desde WS-253 la barra de pestañas existe siempre en la ventana
// principal («Avisos» e «Historial de cortes»); las extensiones añaden las suyas a continuación. Una pestaña `Locked`
// enseña la tarjeta `LockInfo` en lugar de su vista (o encima, en sólo lectura); `Hidden` no llega aquí. Desde WS-261
// el panel no conoce ninguna pestaña aportada por su nombre (la de «Procesos» es de la edición de pago): los datos de
// cada vista los lleva ella misma por el contexto de su extensión. WS-253 (a), ronda 4 (N7 = Q): este panel es también
// el de los AVISOS. Con la parte de avisos activada
// (`setAlertsPart(true)`, la ventana principal lo hace) el panel lleva dos partes: «Avisos» (la lista de la ventana,
// con sus botones de fila) e «Historial de cortes» (lo de siempre), con la barra de pestañas siempre visible. Lo abre
// el indicador único «N cortes · M avisos» de la barra superior; qué parte se ve primero lo decide `open(anchor, id)`.
// @thread main

#include "backlinedsp/ui/DesignComponent.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/IconButton.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/extension/UiExtension.h"
#include "backlinedsp/ui/rack/CutsModel.h"

#include "backlinedsp/audio/AudioDevice.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Lo que el panel necesita del dispositivo además del estado de los cortes.
struct CortesContext
{
    std::string backend; ///< `engine.audio.backend` («Windows Audio», «ASIO»...): decide el consejo
    EngineState engine = EngineState::Closed;
    bool showMode = false;
    int bufferSize = 0;
    std::vector<int> bufferSizes;
    double sampleRate = 0.0;
    friend bool operator==(const CortesContext&, const CortesContext&) = default;
};

/// WS-190 (b): una pestaña aportada por una extensión, ya resuelta (`Hidden` no llega: el registro la quitó).
struct CortesTabSpec
{
    std::string id;             ///< identifica la pestaña (`setTab`, `ExtensionContext::openCutsPanel`)
    std::string title;          ///< «Procesos»
    std::string accessibleName; ///< «Pestaña Procesos del equipo»
    std::string helpId;         ///< ayuda del botón de la pestaña
    ext::Availability availability = ext::Availability::Available; ///< `Available` o `Locked`
    ext::LockInfo lock;                                            ///< la tarjeta, con `Locked`
    bool readOnlyWhenLocked = false; ///< `Locked`: la vista se ve en sólo lectura con la tarjeta encima
    std::function<std::unique_ptr<ext::ExtensionView>()> create; ///< crea la vista al verse por primera vez
    std::function<void(const std::string& actionId)> runAction;  ///< botón de la tarjeta (`UiExtension::runAction`)
};

class CortesPanel final : public DesignComponent, private juce::Timer
{
public:
    CortesPanel();
    ~CortesPanel() override;

    using DesignComponent::setStyle;

    // ---- Estado
    void setState(const CutsSummary& summary, const CortesContext& context);
    void setLog(const CutsLog& log);
    // ---- WS-190 (b): lista de pestañas
    /// Las pestañas aportadas por las extensiones, en orden; vacía = sin barra de pestañas. Si la que estaba a la vista
    /// ya no existe, vuelve a «Cortes». No toca el motor ni pide nada.
    void setExtensionTabs(std::vector<CortesTabSpec> tabs);
    /// Detalle extra de un corte en el historial (la unión de `UiExtension::cutDetail`); vacío = ninguno.
    void setCutDetailProvider(std::function<std::string(const CutEntry&)> provider);
    /// Elige la pestaña por id: «cortes» o "" = la de core; un id que ninguna extensión aporta se ignora.
    void setTab(std::string_view id);
    [[nodiscard]] const std::string& tabId() const noexcept
    {
        return tabId_;
    }
    /// ¿Se ve la barra de pestañas? Sólo si alguna extensión aporta una.
    [[nodiscard]] bool hasTabBar() const noexcept;
    /// «cortes» y los ids aportados, en el orden de la barra.
    [[nodiscard]] std::vector<std::string> tabIds() const;
    /// Botón de la pestaña (`""`/«cortes» = la de core); nullptr si no existe.
    [[nodiscard]] IconButton* tabButtonFor(std::string_view id) noexcept;
    /// La vista aportada de esa pestaña (nullptr si no se creó todavía o la tarjeta de bloqueo la sustituye).
    [[nodiscard]] ext::ExtensionView* extensionView(std::string_view id) noexcept;
    /// Alto del cuerpo de esa pestaña aportada tras el último reparto (0 si no existe o no se ha repartido).
    [[nodiscard]] int extensionBodyHeight(std::string_view id) const;
    /// ¿Se pinta la tarjeta `LockInfo` de esa pestaña? Su texto (título, motivo, botón) y su botón de acción.
    [[nodiscard]] bool lockCardShown(std::string_view id) const;
    [[nodiscard]] juce::String lockCardText(std::string_view id) const;
    [[nodiscard]] IconButton* lockActionButton(std::string_view id) noexcept;
    /// Lo que cambió en la fuente: se lo pasa a las vistas aportadas que ya existen.
    void handleChange(const RackChange& change);
    /// Reloj de pared en ms desde 1970 (por defecto `juce::Time::currentTimeMillis`); las pruebas lo inyectan.
    void setClock(std::function<std::int64_t()> clock);
    /// Componentes que siguen recibiendo los toques con el panel abierto (PÁNICO, el contador, «?»).
    void addPassThrough(juce::Component* component);

    // ---- WS-253 (a), ronda 4: la parte «Avisos»
    /// Id de la pestaña de avisos.
    static constexpr std::string_view kAlertsTabId = "avisos";
    /// Activa la parte «Avisos» (primera pestaña, siempre con barra de pestañas). Sin ella el panel es el de siempre.
    void setAlertsPart(bool enabled);
    [[nodiscard]] bool alertsPart() const noexcept
    {
        return alertsPart_;
    }
    /// Las filas de la lista de avisos (la ventana las pone al día mientras la parte está a la vista).
    void setAlertRows(std::vector<NoticePanelRow> rows);
    /// La lista embebida (para pruebas y capturas): filas, botones de acción y desplazamiento.
    [[nodiscard]] NoticePanel& alertsList() noexcept;
    /// ¿Está a la vista la parte «Avisos»?
    [[nodiscard]] bool alertsShown() const noexcept
    {
        return open_ && alertsPart_ && tabId_ == kAlertsTabId;
    }
    /// Botón de la pestaña «Avisos».
    [[nodiscard]] IconButton& alertsTabButton() noexcept;
    /// Se tocó el botón de acción de la fila de la clave dada.
    std::function<void(const std::string&)> onAlertAction;
    /// Pasa a verse una parte: «avisos», «cortes» o el id de una aportada (al abrir y al cambiar de pestaña).
    std::function<void(const std::string&)> onShown;

    // ---- Abrir y cerrar. `anchor` = zona del contador en coordenadas del padre; el panel cubre al padre.
    /// `tabId` = la parte con la que se abre («avisos», «cortes» o vacío = «cortes»; una que no exista = «cortes»).
    void open(juce::Rectangle<int> anchor, std::string_view tabId = {});
    void close();
    [[nodiscard]] bool isOpen() const noexcept
    {
        return open_;
    }
    /// El padre cambió de tamaño o el contador se movió.
    void reposition(juce::Rectangle<int> anchor);

    // ---- Órdenes que salen del panel
    std::function<void()> onReset;
    std::function<void()> onExport;
    std::function<void(const std::string&)> onCopy; ///< texto del resumen para el portapapeles
    std::function<void()> onGoToDevice;
    std::function<void(std::uint64_t)> onRequestLog; ///< `audio.xrunLog {sinceSeq}`
    std::function<void()> onClosed;
    /// Esc no cierra el panel mientras esto devuelva true (el modo ayuda se lleva el primer Esc).
    std::function<bool()> escapeBlocked;

    // ---- Pruebas y capturas
    [[nodiscard]] juce::Rectangle<int> cardBounds() const;
    [[nodiscard]] IconButton& resetButton() noexcept;
    [[nodiscard]] IconButton& exportButton() noexcept;
    [[nodiscard]] IconButton& copyButton() noexcept;
    [[nodiscard]] IconButton& closeButton() noexcept;
    [[nodiscard]] IconButton& deviceButton() noexcept;
    [[nodiscard]] IconButton& filterButton(cuts::HistoryFilter filter) noexcept;
    void setFilter(cuts::HistoryFilter filter);
    [[nodiscard]] cuts::HistoryFilter filter() const noexcept;
    /// Todo el texto que se pinta en el cuerpo, una línea por bloque (para comprobar frases sin leer píxeles).
    [[nodiscard]] juce::String bodyText() const;
    [[nodiscard]] const std::vector<cuts::HistoryRow>& historyRows() const noexcept;
    /// Un toque en la fila de historial con ese `seq` (abre o cierra su detalle).
    void selectHistoryRow(std::uint64_t seq);
    [[nodiscard]] std::uint64_t selectedHistorySeq() const noexcept;
    /// Rectángulo de cada fila del historial (más reciente primero) en las coordenadas de la lista.
    [[nodiscard]] std::vector<juce::Rectangle<int>> historyRowBounds() const;
    [[nodiscard]] int bodyHeight() const;
    /// Desplaza el cuerpo hasta el cuadro «Qué probar primero» (capturas y pruebas).
    void scrollToAdvice();
    /// Desplaza el cuerpo hasta el final (historial y botones de abajo).
    void scrollToEnd();
    [[nodiscard]] int logRequests() const noexcept
    {
        return logRequests_;
    }
    /// Un segundo del temporizador (pública para pruebas): refresca los «hace N s», le da su reloj a la vista de la
    /// pestaña y reintenta el historial.
    void tickOnce();

    // juce::Component
    void paint(juce::Graphics&) override;
    bool hitTest(int x, int y) override;
    void mouseDown(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    class Card;
    void timerCallback() override;
    void layoutCard();
    void requestLogIfStale(bool force);
    [[nodiscard]] std::int64_t nowMs() const;

    std::unique_ptr<Card> card_;
    std::vector<juce::Component::SafePointer<juce::Component>> passThrough_;
    std::function<std::int64_t()> clock_;
    juce::Rectangle<int> anchor_;
    CutsSummary summary_;
    CortesContext context_;
    CutsLog log_;
    bool open_ = false;
    bool requested_ = false;
    std::uint64_t requestedSeq_ = 0;
    std::int64_t lastRequestMs_ = 0;
    int logRequests_ = 0;
    // WS-190 (b): pestaña a la vista ("" = «Cortes») y detalle extra de las extensiones
    std::string tabId_;
    bool alertsPart_ = false; // WS-253 (a), ronda 4
    std::function<std::string(const CutEntry&)> cutDetail_;
};
} // namespace backlinedsp::ui
