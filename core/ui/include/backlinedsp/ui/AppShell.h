#pragma once

// Ventana principal de la app sobre el motor real (WS-039 b): el Rack (con I/O, Snapshots y Cadena desde su barra
// inferior) más lo que el Rack no sabe: el estado del enlace con el motor y los avisos de los comandos. Nada es modal:
// la franja de conexión y el panel de arranque/error son componentes de la propia ventana. WS-253 (a): ya no hay avisos
// flotantes: lo que no se pudo sale en la línea de motivo de la franja de modos y lo que conviene saber, en la lista de
// avisos (indicador «Avisos» de la franja de modos).

#include "backlinedsp/ui/AppMenu.h"
#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/CommandPalette.h"
#include "backlinedsp/ui/EngineRestart.h"
#include "backlinedsp/ui/HelpTexts.h"
#include "backlinedsp/ui/KeyBridge.h"
#include "backlinedsp/ui/NoticePanel.h"
#include "backlinedsp/ui/PairingPanel.h"
#include "backlinedsp/ui/PanicMenu.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/SettingsView.h"
#include "backlinedsp/ui/SystemDialogGate.h"
#include "backlinedsp/ui/TextField.h"
#include "backlinedsp/ui/WsButton.h"
#include "backlinedsp/ui/extension/ExtensionLayerHost.h" // WS-353 (c)
#include "backlinedsp/ui/extension/UiExtension.h"
#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/EngineAlertsLogic.h"
#include "backlinedsp/ui/rack/KeyMap.h"
#include "backlinedsp/ui/rack/LoadSummary.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"
#include "backlinedsp/ui/rack/ProtocolRackSource.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace backlinedsp::ui
{
struct AppShellOptions
{
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    TextScale textScale = TextScale::Normal; ///< WS-085: tamaño de texto (independiente de la densidad)
    bool showThumbnails = true;              ///< WS-073: preferencia «Miniaturas en el rack» (con No, la inicial)
    bool reduceMotion = false;   ///< WS-093: «Reducir movimiento» (el cajón de biblioteca abre sin transición)
    bool compactModeBar = false; ///< WS-114 (b): «Barra de modos compacta (sólo iconos)»
    std::filesystem::path
        uiPrefsDir;           ///< WS-075: carpeta de `ui-prefs.json` (fijados en la tira); vacía = sólo en memoria
    bool animate = true;      ///< false: el Rack no pide niveles ni llama a update() (capturas y pruebas)
    bool realDevices = false; ///< la pantalla I/O lista los dispositivos reales (sólo lista, nunca abre)
    bool autoRefresh = true;  ///< temporizador interno a 10 Hz; false: las pruebas llaman a refresh()
    /// WS-190 (b), enchufe de la interfaz (ADR-0015, I1): las extensiones que entrega la app de cada edición.
    /// Vacío = ninguna: el panel de cortes sólo tiene «Avisos» e «Historial de cortes».
    ext::UiExtensions extensions;
};

class AppShell : public juce::Component, public PanicKeyTarget, public ext::ExtensionContext, private juce::Timer
{
public:
    static constexpr int noticeMs = 5000; ///< sin uso desde WS-253 (a) (la línea de motivo dura `ReasonLine::kShowMs`)

    AppShell(IRackSource& source, AppShellOptions options);
    ~AppShell() override;

    /// WS-179 (b), F2: los campos de texto (`TextField`) de la ventana le pasan el atajo de PÁNICO antes de usar la
    /// tecla.
    bool tryPanicShortcut(const juce::KeyPress& key) override
    {
        return tryPanicKey(key);
    }

    /// Estado del enlace en cada refresco. Sin proveedor, la shell supone enlace vivo con estado.
    void setInputsProvider(std::function<ShellInputs()> provider);

    /// Resultado de un comando del protocolo: si no fue bien, el motivo sale en la línea de motivo (con el texto del
    /// motor); un aviso del motor que no provocó el usuario va a la lista de avisos.
    void showOutcome(const CommandOutcome& outcome);
    /// WS-253 (a): Info = confirmación (no se muestra); Warning y Error = línea de motivo. Quien necesite la lista usa
    /// `postAlert`.
    void showNotice(const ShellNotice& notice, int durationMs = noticeMs) override;
    /// WS-253 (a): un suceso o un fallo para la lista de avisos (indicador «Avisos»). `key` lo identifica (la misma
    /// clave lo sustituye), `affectsSound` lo pone en rojo mientras siga vigente (`resolveAlert` lo apaga) y `action`,
    /// si no es vacío, es el botón de la fila (`onCenterAction` lo atiende).
    void postAlert(const std::string& key, const std::string& text, const std::string& action = {},
                   bool affectsSound = false, bool warning = true);
    /// WS-253 (a): el fallo `key` ya no sigue vigente (queda en la lista, el indicador deja de estar en rojo).
    void resolveAlert(const std::string& key);

    // ---- WS-190 (b): lo que la ventana presta a las extensiones de la interfaz (ADR-0015, I1) -----------------------
    IRackSource& source() override
    {
        return source_;
    }
    [[nodiscard]] bool showMode() const override;
    [[nodiscard]] bool linkAlive() const override;
    void copyToClipboard(const std::string& utf8, const std::string& statusText) override;
    /// WS-353 (c): abre la capa aportada `layerId` (`ExtensionLayerHost`) bajo la barra superior, como Ajustes. Una
    /// sola capa aportada a la vez y se excluye con Ajustes (abrir una cierra la otra); al abrirla con éxito cierra
    /// también el panel de cortes y la paleta, pero la paleta, el panel de cortes, el emparejado y la lista de avisos
    /// NO la cierran al abrirse después (igual que con Ajustes). Id desconocido, de una extensión oculta o no permitido
    /// con SHOW
    /// (`readOnlyInShow` falso, con motivo en la línea de motivo) = no hace nada y no cierra nada. Abrir la que ya está
    /// abierta no la recrea. Una capa con `readOnlyInShow` falso abierta se cierra al entrar en SHOW (mismo motivo).
    void openLayer(std::string_view layerId) override;
    /// WS-353 (c): cierra la capa aportada (idempotente) y devuelve el foco. `layerOpen()` es falso al instante; la
    /// vista se destruye en el siguiente ciclo (ver `ExtensionLayerHost::close`), así que un botón de la propia vista
    /// puede llamar aquí.
    void closeLayer();
    void refreshLayer(); ///< la disponibilidad de la capa abierta cambió (o la extensión se ocultó)
    [[nodiscard]] bool layerOpen() const noexcept
    {
        return layerHost_->isOpen();
    }
    [[nodiscard]] ext::ExtensionLayerHost& layerHost() noexcept
    {
        return *layerHost_;
    }
    /// WS-353 (c): ver `ExtensionContext::goToChannel`. Cierra la capa aportada y Ajustes (lo que hace Ajustes al
    /// navegar) sólo si el canal existe.
    void goToChannel(std::string_view channelId) override;
    void openCutsPanel(std::string_view tabId) override;
    /// Abre Ajustes y elige la sección aportada `sectionId` (WS-269 d2b); si no existe, abre Ajustes como siempre.
    void openSettings(std::string_view sectionId) override;
    [[nodiscard]] std::filesystem::path userDataDirectory() const override;
    // --- WS-269 (d2b): avisos, reinicio del motor y diálogo de archivo para las extensiones
    /// Entrada «ext:<extensionId>:<key>» de la lista de avisos: ámbar, nunca roja, no es de la sesión (sobrevive a
    /// `session.new`). La lista no se abre sola. El botón de la fila llama a `UiExtension::runAction(actionId)`.
    void postAlert(const ext::ExtensionAlert& alert) override;
    void removeAlert(std::string_view extensionId, std::string_view key) override;
    /// Las mismas comprobaciones que V4 («Reiniciar el motor»), más «ya está reiniciando» y «no hay cómo reiniciar».
    [[nodiscard]] std::string engineRestartBlockedReason() const override;
    /// Empieza el reinicio sin la pregunta «¿Reiniciar el motor?»; devuelve el motivo si no puede (y no hace nada).
    std::string requestEngineRestart() override;
    bool chooseFileToOpen(std::string title, std::string patterns,
                          std::function<void(const std::filesystem::path&)> chosen) override;
    /// Diálogo nativo de abrir un archivo: recibe título y filtros y debe llamar a `chosen` UNA vez (ruta vacía si se
    /// cancela o si la guarda de diálogos está ocupada). Lo conecta `AppRoot` a `juce::FileChooser` por `dialogGate()`;
    /// las pruebas y capturas inyectan el suyo y sin él no se abre nada.
    std::function<void(const std::string& title, const std::string& patterns,
                       std::function<void(const std::string&)> chosen)>
        onChooseOpenFile;

    /// Un paso del temporizador: relee el proveedor, caduca el aviso y recoloca lo que cambió. Pública para pruebas.
    void refresh(juce::uint32 nowMs);

    /// El usuario pulsó el botón de la franja o del panel ("Relanzar motor", "Reintentar").
    std::function<void()> onRetry;

    // ---- Cerrar la ventana (WS-039 c, ADR-0003) --------------------------------------------------------------------
    /// El usuario quiere cerrar (botón de la ventana). Si hay algo que perder (sesión sucia o modo SHOW) muestra el
    /// panel de confirmación de la propia ventana; si no, avisa de inmediato con CloseAction::Quit.
    void requestClose();
    /// Lo que eligió el usuario (Quit, SaveAndQuit, DiscardAndQuit). Cancelar sólo cierra el panel y no se avisa.
    std::function<void(CloseAction)> onCloseAction;
    /// Muestra el panel con una vista ya decidida (la usa requestClose(); también las capturas).
    void showCloseView(const CloseView& view);
    /// El motor está guardando: el panel pasa a "Guardando…" sin botones. `closing` = guarda para salir (WS-249 b: si
    /// no, guarda antes de abrir otra sesión y el texto lo dice).
    void showSaving(bool closing = true);
    /// El guardado falló: el panel vuelve con el motivo y Reintentar / Salir sin guardar / Cancelar. `discardLabel`
    /// rotula la segunda opción (WS-249 b: «No guardar» antes de abrir otra sesión).
    void showSaveFailure(const std::string& message, const std::string& discardLabel = std::string());
    void hideClosePanel();
    /// WS-249 (b): vuelve a la pregunta que había antes de «Guardando…» (se canceló el diálogo de «Guardar como…»).
    void restoreCloseView();
    /// WS-249 (b): se canceló el panel (botón Cancelar o Esc). Quien monta el flujo olvida lo que esperaba la pregunta.
    std::function<void()> onCloseCancelled;
    /// WS-249 (b): se va a preguntar por cerrar la ventana (`requestClose`). Quien monta el flujo olvida lo que
    /// esperaba otra pregunta (abrir otra sesión): «Guardar y salir» no debe terminar abriéndola.
    std::function<void()> onCloseRequested;
    /// WS-249 (b), ronda 2: ¿se aplaza la petición de cerrar la ventana? Devuelve true si hay un diálogo del sistema
    /// abierto: el cierre queda en espera y el flujo vuelve a pedirlo cuando el diálogo termina.
    std::function<bool()> deferClose;
    /// WS-249 (b), ronda 2: ¿el flujo de sesiones está ocupado (diálogo abierto, guardado en curso o pregunta en
    /// pantalla)? Entonces «Reiniciar el motor…» no abre su panel encima (no pisa la pregunta ni lo pendiente).
    std::function<bool()> sessionFlowBusy;
    /// WS-249 (b), ronda 3: la guarda única de los diálogos del sistema (sesiones, informe, Ajustes). Nunca hay dos
    /// abiertos y, con uno abierto, cerrar la ventana espera.
    [[nodiscard]] std::shared_ptr<SystemDialogGate> dialogGate() const noexcept
    {
        return dialogGate_;
    }
    bool closePanelVisible() const noexcept
    {
        return closePanel_.isVisible();
    }
    const CloseView& closeView() const noexcept
    {
        return closeView_;
    }
    /// Botón `index` del panel (nullptr si no existe). Las pruebas llaman a su onClick.
    WsButton* closeButton(std::size_t index) noexcept
    {
        return closePanel_.button(index);
    }

    // ---- Teclado y paleta de comandos (WS-059)
    // -----------------------------------------------------------------------
    /// Pide guardar la sesión (Ctrl/Cmd+S, Archivo › Guardar o "Guardar sesión" de la paleta). Quien monta la app lo
    /// conecta al motor.
    std::function<void()> onSaveRequested;

    // ---- Sesiones y barra de menús (WS-249 b) ---------------------------------------------------------------------
    /// Nueva, Abrir…, Abrir reciente, Guardar como…, Volver a la versión guardada (menú, paleta, atajos, aviso de
    /// recuperación). Quien monta la app lo conecta a `CloseFlow::request`. Sin esta función no hacen nada.
    std::function<void(const SessionRequest&)> onSessionRequest;
    /// «Mostrar en el explorador» (menú Archivo y Ajustes): sólo se llama desde una elección del usuario.
    std::function<void(const std::string& path)> onRevealInExplorer;
    /// Un fallo de sesión (no se pudo guardar o abrir, archivo rechazado): entrada de la lista de avisos. Las
    /// confirmaciones («Sesión guardada») no existen: no se avisa de lo que el usuario acaba de hacer.
    void showSessionProblem(const std::string& text);
    /// Los menús de ahora (los que se desplegarían). Pública para pruebas y capturas.
    [[nodiscard]] std::vector<MenuSpec> currentMenus();
    /// El reloj de las fechas relativas de los recientes («hoy», «ayer»…). Por defecto el del sistema; los tests y las
    /// capturas inyectan uno fijo.
    void setDateClock(std::function<DateClock()> clock);
    /// La orden de una entrada de menú (la misma que ejecuta una elección real).
    void runMenuCommand(MenuCommand command, const std::string& argument = {});
    /// ¿Se ve la barra de menús dentro de la ventana? No en Táctil (M2), no con la barra del sistema (macOS) y no sin
    /// estado del motor.
    [[nodiscard]] bool menuBarVisible() const noexcept;
    /// Alto de la barra (0 si no se ve).
    [[nodiscard]] int menuBarHeight() const noexcept;
    /// Alto que tiene la barra de menús dentro de la ventana con esa densidad y ese tamaño de texto (0 en Táctil, donde
    /// se oculta). AppRoot lo suma al alto mínimo de la ventana para que el Rack conserve el alto de siempre.
    [[nodiscard]] static int menuBarHeightFor(Density density, TextScale textScale) noexcept;
    juce::MenuBarComponent& menuBar() noexcept
    {
        return *menuBar_;
    }
    AppMenuModel& menuModel() noexcept
    {
        return menuModel_;
    }
    /// Alt+letra abre un menú (las letras salen del idioma activo, `app.shell.menu.mnemonics`: «AVDY» en español,
    /// «FVAH» en inglés): índice del menú que abriría esa pulsación, o -1. No abre nada (los menús son ventanas
    /// emergentes): `keyPressed` hace el resto. Pública para pruebas.
    [[nodiscard]] int menuForMnemonic(const juce::KeyPress& key) const;
    /// macOS: usa la barra del sistema (el mismo modelo) en lugar de la de la ventana. En otras plataformas no hace
    /// nada. Sin compilar ni probar en macOS (WS-249 b).
    void useNativeMenuBar(bool on);
    /// El rótulo de la sesión que se ve ahora («Gira otoño ●»).
    [[nodiscard]] const std::string& shownSessionLabel() const noexcept
    {
        return shownSessionLabel_;
    }
    /// ¿Hay un campo de texto con el foco? Por defecto mira el componente con foco de JUCE; las pruebas lo sustituyen.
    void setTextFocusProbe(std::function<bool()> probe);
    /// Abre la paleta con los comandos disponibles hoy (SHOW, enlace) o la cierra.
    void openPalette();
    void closePalette();
    bool paletteVisible() const noexcept
    {
        return palette_.isOpen();
    }
    CommandPalette& palette() noexcept
    {
        return palette_;
    }
    /// Mapa de teclas vigente: las de la app más los `keyTrigger` de los snapshots de la sesión.
    const KeyMap& keyMap() const noexcept
    {
        return keyMap_;
    }
    /// Manejador de teclado de la ventana: el mismo camino que sigue una pulsación real que ningún hijo consumió.
    bool keyPressed(const juce::KeyPress&) override;

    // ---- Emparejar tablets (WS-037 b, ADR-0008) -------------------------------------------------------------------
    /// De dónde sale el token del motor (engine.json) para el código QR. Se lee al abrir el panel y cada pocos segundos
    /// mientras está abierto; no se guarda al cerrarlo. Sin proveedor no hay QR (sólo la dirección).
    void setPairingTokenProvider(std::function<std::string()> provider);
    /// Abrir (`true`) o cerrar (`false`) la escucha del motor en la red local: `ProtocolRackSource::setLan`. Sin esta
    /// función el interruptor del panel avisa de que no está disponible (demos con motor simulado).
    std::function<CommandResult(bool)> onSetLan;
    /// Abre el panel de emparejamiento (botón "Ajustes" de la barra inferior o "Emparejar una tablet" de la paleta).
    void openPairing();
    void closePairing();
    bool pairingVisible() const noexcept
    {
        return pairing_.isVisible();
    }
    PairingPanel& pairing() noexcept
    {
        return pairing_;
    }

    // ---- Ajustes (WS-061)
    // --------------------------------------------------------------------------------------------
    /// Abre la pantalla Ajustes en esa sección (botón "Ajustes" de la barra inferior o "Ajustes" de la paleta). Con el
    /// modo SHOW activo se abre en sólo lectura.
    void openSettings(SettingsSection section = SettingsSection::Midi);
    void closeSettings();
    bool settingsVisible() const noexcept
    {
        return settings_->isVisible();
    }
    SettingsView& settings() noexcept
    {
        return *settings_;
    }
    /// Rutas y versiones de "Datos y sesión" (las conoce quien monta la app).
    void setSettingsInfo(const SettingsInfo& info);
    /// "Ver avisos de terceros": sólo se llama desde un clic del usuario en Ajustes.
    std::function<void()> onOpenNotices;
    // ---- Informe de diagnóstico (WS-051 b) ------------------------------------------------------------------------
    /// "Guardar como…": pide la ruta con `onChooseSavePath` y, si el usuario eligió una, guarda ahí. Lo llaman los
    /// botones de I/O y de Ajustes (siempre desde un clic) y las pruebas. Sin `onChooseSavePath` avisa de que no está
    /// disponible.
    void exportDiagnosticsAs();
    /// Diálogo nativo de guardar: recibe la ruta sugerida (absoluta si se conoce la carpeta de datos) y debe llamar a
    /// `chosen` con la ruta absoluta elegida (o no llamarlo si se cancela). Lo conecta `AppRoot` a `juce::FileChooser`;
    /// las pruebas y capturas lo sustituyen por una ruta inyectada.
    std::function<void(const std::string& suggestedPath, std::function<void(const std::string&)> chosen)>
        onChooseSavePath;
    /// "Abrir carpeta" del aviso de informe guardado. Sólo se llama desde un clic real; sin esta función el botón no
    /// hace nada (así tests y capturas nunca abren el explorador).
    std::function<void(const std::string& folder)> onOpenFolder;
    /// Carpeta del último informe guardado (la acción «Abrir carpeta» de su entrada en la lista de avisos).
    const std::string& reportFolder() const noexcept
    {
        return reportFolder_;
    }

    /// Aplica densidad y tema al momento en toda la ventana (sin reiniciar).
    void applyAppearance(Appearance appearance);
    [[nodiscard]] Appearance appearance() const noexcept
    {
        return {options_.density,        options_.theme,        options_.textScale,
                options_.showThumbnails, options_.reduceMotion, options_.compactModeBar};
    }
    /// El usuario eligió otra densidad o tema en Ajustes (ya aplicado): quien monta la app lo guarda en las
    /// preferencias.
    std::function<void(Appearance)> onAppearanceChanged;
    /// WS-344: el usuario pulsó «Confirmar / Confirm» en Ajustes › Idioma con este idioma (código BCP 47). Quien monta
    /// la app lo guarda y reinicia sólo la interfaz (el motor sigue): no pasa por el aviso de cambios sin guardar ni
    /// por `CloseFlow`, y se rechaza con un aviso con el MODO SHOW activo o con un guardado, «Abrir» o «Nuevo» en curso
    /// o un diálogo de sesión abierto (WS-345 b). Sin conectar no pasa nada.
    std::function<void(const std::string& language)> onLanguageChosen;

    RackView& rack() noexcept
    {
        return *rack_;
    }
    /// WS-160: capa de ayuda de la ventana principal. Atiende todo el árbol (Rack, Ajustes, paleta, emparejado, cierre
    /// y franja de conexión); la del Rack queda suprimida y sólo lleva el estado del modo.
    HelpLayer& helpLayer() noexcept
    {
        return shellHelp_;
    }
    /// WS-160: el escucha de Esc que llevan las capas (pruebas: JUCE lo consulta antes que su `keyPressed`).
    juce::KeyListener& helpEscapeListener() noexcept
    {
        return helpEscape_;
    }
    const ShellView& view() const noexcept
    {
        return view_;
    }
    bool bannerVisible() const noexcept
    {
        return banner_.isVisible();
    }
    bool panelVisible() const noexcept
    {
        return panel_.isVisible();
    }
    /// WS-253 (a): ¿hay un motivo en la línea de la franja de modos? (antes: el aviso flotante de la shell)
    bool noticeVisible() const noexcept
    {
        return rack_->reasonLine().active();
    }
    bool actionVisible() const noexcept
    {
        return action_.isVisible();
    }
    WsButton& actionButton() noexcept
    {
        return action_;
    }
    /// El motivo que está en la línea (vacío si no hay).
    juce::String noticeText() const
    {
        return juce::String::fromUTF8(rack_->reasonLine().text().c_str());
    }
    // ---- Avisos de «cuando la interfaz se cierra sola» (WS-198 c2)
    // ----------------------------------------------------
    /// Esta ventana se conectó a un motor que ya estaba en marcha (no lo lanzó ella): lo dice AppRoot al arrancar y
    /// tras reiniciarlo. Sólo con eso sale el aviso V2.
    void setEngineAdopted(bool adopted) noexcept
    {
        engineAdopted_ = adopted;
    }
    /// «Reiniciar el motor» (V4), tras la confirmación: quien monta la app da los pasos (pedir el cierre del motor en
    /// marcha, mirar su lock y lanzar el de esta aplicación). La shell los ejecuta SIN bloquear la ventana
    /// (`AsyncRestart`): mientras dura el aviso dice «Reiniciando el motor…»; si el motor no vuelve a tiempo, «El motor
    /// no ha vuelto a arrancar…». Sin esta función el botón no hace nada.
    std::function<RestartSteps()> makeRestartSteps;
    RestartOptions restartOptions; ///< las pruebas acortan las esperas
    /// Hora local «HH:MM» de una marca de reloj (milisegundos desde 1970) para los textos de V1 y V2; las pruebas y las
    /// capturas la fijan para que no dependa del reloj ni de la zona.
    std::function<std::string(std::int64_t)> engineClockText;
    /// WS-258: reloj de pared (ms) con el que se sellan los avisos y el refresco; sólo para pruebas (vacío = el del
    /// sistema).
    std::function<std::int64_t()> centerClockMs;
    /// WS-223 (b y c): los detalles de la carga (para pruebas y capturas). La lista de avisos ya no es un panel de la
    /// ventana: es la parte «Avisos» del panel de avisos y cortes (`alertsList()`).
    NoticePanel& noticePanel() noexcept
    {
        return alertPanel_;
    }
    /// WS-253 (a), ronda 4: la lista de avisos (la parte «Avisos» del panel de avisos y cortes; para pruebas y
    /// capturas).
    NoticePanel& alertsList() noexcept;
    [[nodiscard]] const NoticeCenter& noticeCenter() const noexcept
    {
        return center_;
    }
    [[nodiscard]] const LoadTracker& loadTracker() const noexcept
    {
        return loadTracker_;
    }
    /// «Copiar» de los detalles: el texto va al portapapeles. Las pruebas lo sustituyen para no tocarlo.
    std::function<void(const std::string&)> onCopyText;
    /// Fecha y hora de «Copiar» (las pruebas la fijan).
    std::function<std::string()> nowText;
    /// WS-253 (a), ronda 4: la lista de avisos (la parte «Avisos» del panel que abre el indicador de la barra
    /// superior). Sólo se abre al tocar el indicador; nunca se abre sola. Públicas para pruebas y capturas.
    void openAlertList();
    void closeAlertList();
    [[nodiscard]] bool alertListOpen() const noexcept;
    /// Acción del botón de la entrada `key` de la lista (la misma que ejecuta un toque real).
    void runAlertAction(const std::string& key)
    {
        onCenterAction(key);
    }

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    /// Caja de texto de la shell: la franja de conexión o el panel central. Nunca roba toques al Rack.
    class Message final : public WsComponent
    {
    public:
        enum class Style
        {
            Banner,
            Panel
        };
        explicit Message(Style style) : style_(style)
        {
            setInterceptsMouseClicks(false, false);
        }
        void set(NoticeKind kind, const juce::String& title, const juce::String& detail);
        /// Ancho que el botón de acción ocupa a la derecha de la franja; el texto se queda con el resto.
        void setActionReserve(int width)
        {
            actionReserve_ = width;
        }
        void paint(juce::Graphics&) override;

    private:
        Style style_;
        NoticeKind kind_ = NoticeKind::Info;
        juce::String title_, detail_;
        int actionReserve_ = 0;
    };

    /// Panel de confirmación al cerrar: velo que intercepta el ratón (el Rack no se toca debajo) + caja con título,
    /// detalle y botones. No es un diálogo modal del sistema ni arranca un bucle modal.
    class ClosePanel final : public WsComponent
    {
    public:
        ClosePanel();
        void show(const CloseView& view);
        WsButton* button(std::size_t index) noexcept
        {
            return index < buttons_.size() ? buttons_[index].get() : nullptr;
        }
        juce::Rectangle<int> box() const noexcept
        {
            return box_;
        }
        std::function<void(CloseAction)> onChoice;

        /// WS-160 (H2): rectángulo (en coordenadas de la ventana) por el que el velo deja pasar el ratón y el dedo y
        /// que no oscurece: el botón PÁNICO, que funciona siempre.
        void setPassHole(juce::Rectangle<int> hole)
        {
            if (hole == hole_)
                return;
            hole_ = hole;
            repaint();
        }
        bool hitTest(int x, int y) override
        {
            return !hole_.contains(x, y) && juce::Component::hitTest(x, y);
        }

        void paint(juce::Graphics&) override;
        void resized() override;
        bool keyPressed(const juce::KeyPress&) override;

    private:
        void styleChanged() override;
        CloseView view_;
        std::vector<std::unique_ptr<WsButton>> buttons_;
        juce::Rectangle<int> box_, titleArea_, detailArea_, hole_;
    };

    /// WS-160: Esc sale del modo ayuda aunque el foco esté en una capa (Ajustes, paleta, emparejado, cierre), que se
    /// queda con el teclado; JUCE consulta los KeyListener antes que el `keyPressed` del componente.
    class HelpEscapeListener final : public juce::KeyListener
    {
    public:
        explicit HelpEscapeListener(AppShell& owner) : owner_(owner)
        {
        }
        bool keyPressed(const juce::KeyPress& key, juce::Component*) override;

    private:
        AppShell& owner_;
    };

    void timerCallback() override;
    /// WS-160: el atajo de PÁNICO se atiende antes que cualquier capa (también con la paleta o el cierre abiertos).
    bool tryPanicKey(const juce::KeyPress& key);
    /// WS-160 (H6): el foco del teclado vuelve a donde toca al salir del modo ayuda, y la capa lo recupera si una capa
    /// se abre durante el modo.
    void restoreLayerFocus();
    void keepHelpFocus();
    void applyView(const ShellView& view);
    void applyHelpStyle();
    void chooseClose(CloseAction action);
    void layoutAll();
    /// CA-b7 (WS-114 b): las capas de la ventana (Ajustes, paleta, emparejado, diálogo de cierre) tapan el panel de
    /// plugin, cuyo editor es una ventana del motor por encima de la app: se oculta mientras alguna esté abierta.
    void syncEditorCover();
    void syncKeyMap();
    KeyContext keyContext() const;
    void runKeyAction(const KeyResolution& resolution);
    void runPaletteCommand(const PaletteCommand& command);
    void runPanicKey(); ///< WS-050 (b)
    void notifyResult(CommandResult result);
    void restoreFocus();
    void refreshPairing(juce::uint32 nowMs);
    void syncDiagnostics();
    void syncSessionNotices();    ///< WS-249 (b): sesión recuperada de un autoguardado
    void syncSessionLabel();      ///< WS-249 (b): nombre y punto «●» en la barra superior
    void requestRestartConfirm(); ///< WS-249 (b): Audio › Reiniciar el motor…, con confirmación
    void sessionRequest(SessionRequestKind kind, const std::string& path = {});
    [[nodiscard]] MenuExtras menuExtras() const;
    void syncEngineNotices(juce::uint32 nowMs);
    void startRestart();
    void pollRestart(juce::uint32 nowMs);
    void failRestart(const std::string& text);
    /// Reiniciar el motor no puede ofrecerse ni seguir: el motor no es de esta aplicación, hay SHOW o hay cambios sin
    /// guardar que no se pueden guardar. Devuelve el texto del motivo o vacío si puede seguir.
    [[nodiscard]] std::string restartBlockedReason() const;
    [[nodiscard]] bool engineRestartable() const;
    // WS-253 (a): la lista de avisos: los avisos que no se van solos viven en `center_`; el indicador de la barra
    // superior los cuenta y la lista (un panel anclado bajo la barra) los enseña sólo si se toca.
    void centerUpsert(const EngineNoticePlan& plan);
    /// `center_.upsert` con la marca del reloj lógico de WS-258 (ver `AppShell.cpp`).
    void centerPut(CenterNotice notice);
    /// WS-258: `centerClockMs` o el reloj del sistema.
    [[nodiscard]] std::int64_t centerWallMs() const;
    void syncCenter();
    void syncLoadSummary();
    /// WS-253 (b), CA-b4: apaga el rojo de «dispositivo perdido / no se abrió» cuando el audio vuelve a estar en
    /// marcha.
    void syncAudioAlerts();
    /// WS-264 (c2), WS-257 (b): apaga las filas rojas de plugin o de canal (`isSubjectTrackedCode`) cuyo sujeto, ya
    /// visto el fallo, se quita o se sustituye; las de carga y catálogo, también al recuperarse. El sujeto sale del
    /// aviso
    /// (`nodeId`/`channelId`); sin él (motor anterior), sólo `plugin.loadFailed` con el `plN` de su texto.
    void syncPluginAlerts();
    void onCenterAction(const std::string& key);
    /// WS-269 (d2b): vuelve a resolver las secciones de Ajustes aportadas y se las da a Ajustes.
    void refreshExtensionSections();
    /// WS-269 (d2b): clave «ext:…» de la lista de avisos -> la acción de su extensión.
    std::map<std::string, std::pair<std::string, std::string>> extAlertActions_;
    void toggleAlertList();
    void alertPanelClosed();  ///< los detalles de la carga se cerraron («Cerrar», «✕» o Esc)
    void alertsPanelClosed(); ///< el panel de avisos y cortes se cerró (Esc, fuera, «Cerrar» o una capa nueva)
    void alertsPartShown(bool alerts, const std::string& id); ///< una parte del panel pasa a verse
    void pushAlertRows(bool force);                           ///< pone las filas de la lista en el panel
    bool alertsShown_ = false;
    void cancelRestartConfirm(); ///< la confirmación de «Reiniciar el motor» se descarta (cerrar la lista o 10 s)
    void openLoadDetails();
    [[nodiscard]] std::vector<NoticePanelRow> alertRows() const;
    [[nodiscard]] std::vector<NoticePanelRow> detailRows() const;

    IRackSource& source_;
    AppShellOptions options_;
    Theme theme_;
    /// WS-180 (e): LookAndFeel de toda la ventana (Ajustes y las capas de la shell, con sus `Viewport`, menús y campos
    /// de texto anidados, ya no heredan la de JUCE). Va antes que los hijos: se destruye después de ellos.
    BacklineDSPLookAndFeel laf_;
    PanicDefaultLookAndFeelHolder
        panicDefaultLaf_; ///< WS-249 (b) r3: los menús sin LookAndFeel propio también llevan la guarda
    std::shared_ptr<SystemDialogGate> dialogGate_ = std::make_shared<SystemDialogGate>();
    std::function<ShellInputs()> provider_;
    std::unique_ptr<RackView> rack_;
    HelpLayer shellHelp_{*this}; ///< WS-160 (se añade sola como hija; va por encima de todo en modo ayuda)
    HelpEscapeListener helpEscape_{*this};
    Message banner_{Message::Style::Banner};
    Message panel_{Message::Style::Panel};
    WsButton action_;
    std::string reportFolder_; ///< WS-051 (b): carpeta del último informe guardado («Abrir carpeta» de la lista)
    SettingsInfo settingsInfo_;
    std::uint64_t diagnosticsSeen_ = 0;
    ClosePanel closePanel_;
    std::function<DateClock()> dateClock_;
    AppMenuModel menuModel_; ///< WS-249 (b): antes que la barra (se destruye después de ella)
    std::unique_ptr<juce::MenuBarComponent> menuBar_;
    bool nativeMenu_ = false;          ///< macOS: la barra es la del sistema
    CloseView viewBeforeSaving_;       ///< la pregunta que había antes de «Guardando…»
    bool restartConfirmPanel_ = false; ///< el panel abierto es el de «¿Reiniciar el motor?»
    std::string shownSessionLabel_;
    std::string openFailedHandled_; ///< último `session.openFailed` enseñado
    std::int64_t lastCenterSyncMs_ =
        INT64_MAX;                       ///< WS-253 (b): reloj de pared del refresco anterior (ver `clearSession`)
    std::int64_t lastCenterStampMs_ = 0; ///< WS-258: la marca más alta dada a un aviso (reloj lógico de `centerPut`)
    bool audioFaultSeen_ =
        false; ///< WS-253 (b): se vio el audio mal (perdido, con error) desde el último fallo avisado
    /// WS-264 (c2), WS-257 (b): clave de cada fila con seguimiento -> código, sujeto («pl3», «ch2») y lo ya visto de él
    /// (`SubjectWatch`: se reinicia cada vez que la fila pasa a vigente).
    struct SubjectRow
    {
        std::string code;
        std::string subject;
        SubjectWatch watch;
    };
    std::map<std::string, SubjectRow> subjectRows_;
    PairingPanel pairing_;
    std::unique_ptr<SettingsView> settings_;             ///< WS-061
    std::unique_ptr<ext::ExtensionLayerHost> layerHost_; ///< WS-353 (c): la capa aportada abierta, si la hay
    std::function<std::string()> pairingTokenProvider_;
    std::string pairingToken_;
    std::size_t pairingSelected_ = 0;
    bool pairingReveal_ = false;
    juce::uint32 pairingTokenReadMs_ = 0;
    CommandPalette palette_;
    KeyMap keyMap_ = KeyMap::defaults();
    PanicKeyGate panicGate_; ///< WS-050 (b): apagar el pánico por teclado exige repetir la pulsación
    std::string keySignature_, announcedKeyWarning_;
    std::function<bool()> textFocusProbe_;
    CloseView closeView_;
    ShellView view_;
    EngineNoticeMemory engineNotices_; ///< WS-198 (c2): qué avisos de motor ya enseñó esta ventana
    NoticeCenter center_;              ///< WS-223 (c): los avisos que no se van solos, por importancia
    LoadTracker loadTracker_;          ///< WS-223 (b): lo que pasó al abrir la sesión actual
    std::uint64_t loadSerialHandled_ = 0;
    std::string panelSig_;
    NoticePanel alertPanel_; ///< lista de avisos y detalles de la carga (un solo panel, dos usos)
    bool engineAdopted_ = false;
    enum class RestartPhase : std::uint8_t
    {
        Idle,
        Stopping, ///< pidiendo el cierre del motor en marcha y esperando su lock
        Starting  ///< el motor nuevo está lanzado: se espera a que la ventana lo vea
    };
    AsyncRestart restart_;
    RestartPhase restartPhase_ = RestartPhase::Idle;
    bool restartSawDown_ = false; ///< la ventana vio caer la conexión con el motor viejo
    juce::uint32 restartDeadlineMs_ = 0;
    bool restartWasDirty_ = false;   ///< había cambios sin guardar al pedir el reinicio
    bool restartLate_ = false;       ///< el motor no contestó al cierre a tiempo: se vigila su respuesta tardía
    bool restartConfirming_ = false; ///< V4 espera la confirmación de «Reiniciar el motor»
    juce::uint32 restartConfirmUntilMs_ = 0;
    juce::uint32 lastRefreshMs_ = 0;
};
} // namespace backlinedsp::ui
