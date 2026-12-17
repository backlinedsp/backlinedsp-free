#pragma once

#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/ListenLevelBar.h"
#include "backlinedsp/ui/SelectButton.h"
#include "backlinedsp/ui/Tr.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/WsComponent.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/ListenLogic.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/RackState.h"

#include <functional>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
// Fila de la lista de dispositivos: nombre, resumen (canales, "desconectada"...) y marca "EN USO". Toque corto =
// elegir.
class DeviceRow : public WsComponent
{
public:
    DeviceRow();

    /// `summary`: lo que se ve a la derecha ("2 ent / 2 sal", "desconectada", "sólo entrada"). `faulty`: el dispositivo
    /// no se pudo describir; la fila se ve atenuada y con el motivo en color de aviso, pero se puede tocar.
    void setData(const AudioDeviceInfo& device, bool inUse, const std::string& summary, bool faulty);
    const std::string& summary() const noexcept
    {
        return summary_;
    }
    std::function<void()> onSelect;

    static int preferredHeight(Density d)
    {
        return controlHeight(d) + 8;
    }

    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;
    bool keyPressed(const juce::KeyPress&) override;
    void focusGained(FocusChangeType) override
    {
        repaint();
    }
    void focusLost(FocusChangeType) override
    {
        repaint();
    }

private:
    AudioDeviceInfo device_;
    std::string summary_;
    bool inUse_ = false;
    bool faulty_ = false;
};

// Matriz de patch táctil: filas = canales físicos del dispositivo, columnas = canales del rack. Una celda marcada es
// una conexión. Todo se pinta en un único componente (sin un widget por celda) y se resuelve con hitTestPatch().
class PatchMatrix : public WsComponent
{
public:
    explicit PatchMatrix(bool input);

    void setData(const RackState& state, bool locked);
    /// Se llama con el canal del rack (índice) y el físico (desde 1) tocados. La vista decide asignar o quitar.
    std::function<void(int channelIndex, int physical)> onToggle;

    PatchGeometry geometry() const;
    int idealWidth() const
    {
        return geometry().totalWidth();
    }
    int idealHeight() const
    {
        return geometry().totalHeight();
    }
    bool isInput() const noexcept
    {
        return input_;
    }
    /// Lo que hace un toque en la celda; también lo usan las pruebas y las acciones de captura.
    void tapCell(int physical, int channelIndex);
    bool cellAssigned(int physical, int channelIndex) const;
    /// WS-252 (c): la salida física `physical` es de la escucha (auriculares): su fila lleva «Escucha» y no admite
    /// canales.
    bool isListenRow(int physical) const;

    void paint(juce::Graphics&) override;
    void mouseUp(const juce::MouseEvent&) override;

protected:
    void styleChanged() override;

private:
    bool input_;
    bool locked_ = false;
    std::vector<std::string> physicalNames_;
    std::vector<ChannelView> channels_;
    std::vector<int> listenOutputs_; ///< WS-252 (c): sólo en la matriz de salidas
};

// Contenido de la zona de patch: las dos matrices con su título y el resumen de canales libres.
class PatchPanel : public WsComponent
{
public:
    PatchPanel();

    void setData(const RackState& state, bool locked);
    int idealWidth() const;
    int idealHeight() const;

    PatchMatrix& inputs() noexcept
    {
        return inputs_;
    }
    PatchMatrix& outputs() noexcept
    {
        return outputs_;
    }

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    PatchMatrix inputs_{true};
    PatchMatrix outputs_{false};
    juce::String inputsTitle_, outputsTitle_, emptyText_;
    juce::Rectangle<int> inputsTitleArea_, outputsTitleArea_;
};

// Pantalla I/O y ajustes de audio: dispositivo, patch y diagnóstico. Sólo habla con IRackSource; la lista
// de tipos y dispositivos llega de un DeviceScanner que enumera fuera del hilo de UI (nunca abre ningún dispositivo).
// WS-114 (c): ya no es una vista propia. La aloja `ChannelsView` como subpestaña «Dispositivo» del modo Canales
// (`setEmbedded(true)`: sin el botón «◂ Rack», porque se sale cambiando de modo).
class IoView : public WsComponent, private juce::Timer
{
public:
    static constexpr int pollMs = 100;

    IoView(IRackSource& source, std::shared_ptr<DeviceScanner> scanner);
    ~IoView() override;

    /// WS-114 (c): dentro de Canales › Dispositivo. Quita el botón «◂ Rack» y cambia el título de la cabecera.
    void setEmbedded(bool embedded);
    bool embedded() const noexcept
    {
        return embedded_;
    }
    /// Relee el estado de la fuente y el catálogo del enumerador.
    void refresh();
    /// Lanza la enumeración si nunca se hizo y el modo SHOW está apagado.
    void ensureScanned();

    // Acciones: las llaman los botones, las acciones de captura y las pruebas.
    void selectBackend(const std::string& backend);
    /// Tipos de entrada y salida separadas: índice dentro de la lista de entradas / de salidas del tipo mostrado. Pide
    /// la descripción del par (asíncrona) y, al llegar, lo aplica con `IRackSource::selectAudioDevices`.
    void chooseInput(int index);
    void chooseOutput(int index);
    /// Tipos dúplex (ASIO, CoreAudio): índice dentro de la lista de dispositivos del tipo mostrado.
    void chooseDevice(int index);
    /// Describe uno a uno los dispositivos del tipo mostrado (canales y `error` por dispositivo).
    void requestDetail();
    void chooseSampleRate(double rate);
    void chooseBufferSize(int frames);
    /// WS-048 (b): presupuesto de latencia por canal (ms; 0 = sin presupuesto). Sólo avisa; el motor no lo aplica.
    void chooseLatencyBudget(float ms);
    // ---- WS-252 (c): bloque «Escucha (auriculares)» (por dónde suenan los solos). Las llaman los controles del
    // bloque, las acciones de captura y las pruebas; todas pasan por `IRackSource::setListen/clearListen`.
    /// Designa las salidas de escucha (vacío = quitar la escucha). Con SHOW no cambia nada y lo dice.
    void chooseListenOutputs(const std::vector<int>& outputs);
    void chooseListenPoint(bool afl);
    void chooseListenLevel(float db);
    /// ¿Se enseña el bloque? Con un motor anterior a WS-252 (que no publica la escucha) no.
    [[nodiscard]] bool listenBlockVisible() const noexcept
    {
        return listenShown_;
    }
    SelectButton& listenSelect() noexcept
    {
        return listenSelect_;
    }
    /// WS-253 (b), CA-b6: zona de la etiqueta de fila `text` del bloque («Sale por», «Punto», «Nivel») en las mismas
    /// coordenadas que sus controles (las del contenido de la lista). Vacía si no existe.
    [[nodiscard]] juce::Rectangle<int> captionArea(const juce::String& text) const
    {
        for (const auto& label : labels_)
            if (label.kind == LabelKind::Caption && label.text == text)
                return label.area;
        return {};
    }
    WsButton& listenPointButton(bool afl) noexcept
    {
        return afl ? listenAfl_ : listenPfl_;
    }
    ListenLevelBar& listenLevelBar() noexcept
    {
        return listenLevel_;
    }
    /// Texto que sustituye al desplegable cuando ninguna salida está libre (vacío si hay desplegable).
    [[nodiscard]] const juce::String& listenNoFreeText() const noexcept
    {
        return listenNoFree_;
    }
    /// Frase de estado del bloque (la que se pinta bajo los controles) y si es un aviso.
    [[nodiscard]] const juce::String& listenStatusText() const noexcept
    {
        return listenStatus_;
    }
    [[nodiscard]] bool listenStatusIsWarning() const noexcept
    {
        return listenStatusWarning_;
    }
    /// Explicación de por qué «Sale por» está bloqueado con SHOW (vacía sin SHOW).
    [[nodiscard]] const juce::String& listenLockedText() const noexcept
    {
        return listenLocked_;
    }
    /// Avanza el medidor de la escucha (el Rack lo llama a 30 Hz mientras Dispositivo está a la vista).
    void tickMeters();
    /// Dónde está el bloque en la columna izquierda (para desplazarla en las capturas): su borde superior y el
    /// inferior.
    [[nodiscard]] int listenBlockTop() const noexcept
    {
        return listenTop_;
    }
    [[nodiscard]] int listenBlockBottom() const noexcept
    {
        return listenBottom_;
    }
    void tapInput(int channelIndex, int physical);
    void tapOutput(int channelIndex, int physical);
    void startLoopback();
    void cancelLoopback(); ///< WS-054 (b): cancela la medida en curso
    void resetXruns();
    /// WS-051 (b): guarda el informe de diagnóstico en la ruta por defecto del motor (sin diálogo). El toast con la
    /// ruta lo muestra AppShell cuando llega la respuesta.
    void exportDiagnostics();
    /// WS-051 (b): "Guardar como…". Avisa a quien monta la app (`onSaveDiagnosticsAs`), que abre el diálogo nativo
    /// sólo desde este clic. Sin esa función dice "Aún no disponible".
    void exportDiagnosticsAs();
    void rescan();
    /// Desplaza la columna izquierda (para capturas de pantalla que enseñen el final de la lista).
    void scrollLeftTo(int y)
    {
        viewport_.setViewPosition(0, y);
    }

    const std::string& browsedBackend() const noexcept
    {
        return browsedBackend_;
    }
    int backendCount() const noexcept
    {
        return static_cast<int>(backendChips_.size());
    }
    int deviceRowCount() const noexcept ///< filas de la lista dúplex
    {
        return static_cast<int>(deviceRows_.size());
    }
    int inputRowCount() const noexcept ///< filas de la lista de entradas (tipos separados)
    {
        return static_cast<int>(inputRows_.size());
    }
    int outputRowCount() const noexcept
    {
        return static_cast<int>(outputRows_.size());
    }
    DeviceRow* inputRow(int index)
    {
        return inputRows_[static_cast<std::size_t>(index)].get();
    }
    DeviceRow* outputRow(int index)
    {
        return outputRows_[static_cast<std::size_t>(index)].get();
    }
    /// El tipo mostrado separa entradas y salidas (dos listas) o es dúplex (una).
    bool separateMode() const noexcept
    {
        return separateMode_;
    }
    /// Línea de estado de la descripción del par: "Describiendo...", el motivo del fallo o los avisos.
    const juce::String& describeInfo() const noexcept
    {
        return describeInfo_;
    }
    bool describePending() const noexcept
    {
        return pendingId_ != 0;
    }
    WsButton& detailButton() noexcept
    {
        return detail_;
    }
    bool scanning() const noexcept
    {
        return scanner_ != nullptr && scanner_->scanning();
    }
    bool showLocked() const noexcept
    {
        return showMode_;
    }
    /// Texto de la lista de dispositivos cuando no hay filas ("Buscando...", "No se encontraron...").
    const juce::String& deviceListInfo() const noexcept
    {
        return deviceListInfo_;
    }
    PatchPanel& patch() noexcept
    {
        return patch_;
    }
    WsButton& loopbackButton() noexcept
    {
        return loopback_;
    }
    WsButton& cancelLoopbackButton() noexcept ///< WS-054 (b): sólo visible mientras mide
    {
        return cancelLoopback_;
    }
    WsButton& resetButton() noexcept
    {
        return reset_;
    }
    WsButton& rescanButton() noexcept
    {
        return rescan_;
    }
    WsButton& exportButton() noexcept ///< WS-051 (b)
    {
        return export_;
    }
    WsButton& exportAsButton() noexcept ///< WS-051 (b)
    {
        return exportAs_;
    }
    int budgetChipCount() const noexcept ///< WS-048 (b)
    {
        return static_cast<int>(budgetChips_.size());
    }
    WsButton* budgetChip(int index)
    {
        return budgetChips_[static_cast<std::size_t>(index)].get();
    }
    WsButton* rateChip(int index)
    {
        return rateChips_[static_cast<std::size_t>(index)].get();
    }
    int rateChipCount() const noexcept
    {
        return static_cast<int>(rateChips_.size());
    }
    DeviceRow* deviceRow(int index)
    {
        return deviceRows_[static_cast<std::size_t>(index)].get();
    }
    /// Alto del contenido de la columna izquierda (para comprobar que hay scroll en Táctil).
    int leftContentHeight() const
    {
        return listContent_.getHeight();
    }

    std::function<void(CommandResult, const juce::String&)> onResult; ///< resultado + texto si fue Ok
    std::function<void(const juce::String&, NoticeClass)> onStatus;
    std::function<void()> onClose;             ///< volver al Rack
    std::function<void()> onSaveDiagnosticsAs; ///< WS-051 (b): sólo se llama desde un clic en "Guardar como…"

    void paint(juce::Graphics&) override;
    void resized() override;

protected:
    void styleChanged() override;

private:
    enum class LabelKind
    {
        Heading,
        Caption,
        Value,
        Mono,
        Info,
        Warning,
        Banner
    };
    struct Label
    {
        juce::Rectangle<int> area;
        juce::String text;
        LabelKind kind = LabelKind::Value;
    };
    class LeftContent : public juce::Component
    {
    public:
        explicit LeftContent(const IoView& owner) : owner_(owner)
        {
        }
        void paint(juce::Graphics& g) override
        {
            owner_.paintLabels(g);
        }

    private:
        const IoView& owner_;
    };

    void timerCallback() override;
    void report(CommandResult result, const juce::String& okText = {});
    void syncCatalog();
    void syncDescribe();
    void requestPair(const std::string& input, const std::string& output);
    void rebuildChips();
    void layoutLeft();
    void layoutPatch();
    void paintLabels(juce::Graphics& g) const;
    const DeviceCatalog::Entry* browsedEntry() const;
    const std::vector<AudioDeviceInfo>& browsedDevices() const;
    void ensureBrowsedBackend();

    IRackSource& source_;
    std::shared_ptr<DeviceScanner> scanner_;
    DeviceCatalog catalog_;
    std::uint64_t seenRevision_ = ~std::uint64_t{0};
    bool everScanned_ = false;
    bool lastScanning_ = false;
    bool showMode_ = false;
    std::string browsedBackend_;
    juce::String deviceListInfo_;
    juce::String describeInfo_;
    std::uint64_t pendingId_ = 0; ///< descripción del par pedida y aún sin aplicar (0 = ninguna)
    bool separateMode_ = false;
    bool embedded_ = false; ///< WS-114 (c)

    WsButton close_{tr("app.io.back")};
    juce::Viewport viewport_;
    LeftContent listContent_{*this};
    std::vector<std::unique_ptr<WsButton>> backendChips_, rateChips_, bufferChips_, budgetChips_;
    std::vector<float> budgetValues_; ///< WS-048 (b): 0 = sin presupuesto
    std::vector<std::unique_ptr<DeviceRow>> deviceRows_, inputRows_, outputRows_;
    std::vector<double> rateValues_;
    std::vector<int> bufferValues_;
    HelpZone xrunZone_{"io.xruns"}; // WS-154: ayuda del contador pintado «Cortes de audio: N»
    WsButton rescan_{tr("app.io.rescan")};
    WsButton detail_{tr("app.io.detail")};
    WsButton reset_{tr("app.io.reset")}; // WS-153 (c): el mismo rótulo que el panel de cortes
    WsButton loopback_{tr("app.io.loopback.button")};
    WsButton cancelLoopback_{tr("app.io.loopback.cancelButton")}; ///< WS-054 (b)
    // WS-252 (c): bloque «Escucha (auriculares)»
    SelectButton listenSelect_;
    WsButton listenPfl_{"PFL"}, listenAfl_{"AFL"};
    ListenLevelBar listenLevel_;
    HelpZone listenZone_{"io.listen"}; // ayuda del encabezado y de la frase de estado del bloque
    std::vector<listen::OutputOption> listenOptions_;
    bool listenShown_ = false;
    juce::String listenNoFree_, listenStatus_, listenLocked_;
    bool listenStatusWarning_ = false;
    int listenTop_ = 0, listenBottom_ = 0;
    WsButton export_{tr("app.settings.diagnostics.export")};   ///< WS-051 (b)
    WsButton exportAs_{tr("app.settings.diagnostics.saveAs")}; ///< WS-051 (b)
    std::vector<Label> labels_;

    juce::Viewport patchViewport_;
    PatchPanel patch_;
    juce::String headerTitle_, headerStatus_;
    juce::Rectangle<int> headerArea_, patchHeadingArea_;
};
} // namespace backlinedsp::ui
