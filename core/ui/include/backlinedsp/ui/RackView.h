#pragma once

#include "backlinedsp/ui/BacklineDSPLookAndFeel.h"
#include "backlinedsp/ui/BankBar.h"
#include "backlinedsp/ui/ChainView.h"
#include "backlinedsp/ui/ChannelColumn.h"
#include "backlinedsp/ui/ChannelsView.h"
#include "backlinedsp/ui/CortesPanel.h"
#include "backlinedsp/ui/FloatingEditors.h"
#include "backlinedsp/ui/HelpLayer.h"
#include "backlinedsp/ui/IoView.h"
#include "backlinedsp/ui/MappingView.h"
#include "backlinedsp/ui/OutputSection.h"
#include "backlinedsp/ui/OverviewView.h"
#include "backlinedsp/ui/PluginLibraryView.h"
#include "backlinedsp/ui/PluginScreen.h"
#include "backlinedsp/ui/RackBars.h"
#include "backlinedsp/ui/SnapshotsView.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/BankLogic.h"
#include "backlinedsp/ui/rack/ModeNav.h"
#include "backlinedsp/ui/rack/OverviewLogic.h"
#include "backlinedsp/ui/rack/PanelSideLogic.h"
#include "backlinedsp/ui/rack/RackGrid.h"
#include "backlinedsp/ui/rack/RemoveLogic.h"
#include "backlinedsp/ui/rack/SettingsLogic.h"
#include "backlinedsp/ui/rack/TemplateLogic.h"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::ui
{
struct RackViewOptions
{
    Density density = Density::Normal;
    ThemeMode theme = ThemeMode::Dark;
    bool animate = true; ///< false: no se piden niveles a la fuente (vista estática, p. ej. capturas reproducibles)
    /// WS-190 (b), enchufe de la interfaz (ADR-0015, I1): las extensiones que entrega la app (pestañas del panel de
    /// cortes, entradas de paleta, ayuda, detalle de cortes). Vacío = ninguna: el panel de cortes no tiene barra de
    /// pestañas.
    ext::UiExtensions extensions;
    /// Lo que la ventana presta a las extensiones (la implementa `AppShell`). Con nullptr, el Rack usa uno propio
    /// mínimo (pruebas y capturas sin shell).
    ext::ExtensionContext* extensionContext = nullptr;
};

// Vista Rack: barra superior, franja de modos (WS-114 b), columnas de canal con scroll. Sólo habla con
// IRackSource: no conoce el motor ni el modelo de sesión. Los medidores se refrescan a 30 Hz; los cambios de estructura
// llegan por el oyente de la fuente y repintan sólo las columnas afectadas.
class RackView : public juce::Component, public juce::DragAndDropContainer, private juce::Timer
{
public:
    static constexpr int animationHz = 30;

    RackView(IRackSource& source, RackViewOptions options);
    ~RackView() override;

    void setDensity(Density density);
    void setThemeMode(ThemeMode mode);
    Density density() const noexcept
    {
        return density_;
    }
    ThemeMode themeMode() const noexcept
    {
        return theme_.mode();
    }

    /// Alto de ventana con el que una tira muestra sin scroll `slotCount` tarjetas llenas (WS-075: el fader ocupa el 25
    /// % del alto útil, así que se resuelve el punto fijo de `F` y `Z`).
    int idealHeight(int slotCount) const;

    /// WS-075: preferencias de UI (fijados en la tira). Con carpeta se leen y se guardan en `ui-prefs.json`; sin ella
    /// sólo viven en memoria (pruebas y capturas).
    void setUiPrefsDirectory(std::filesystem::path directory);
    /// WS-073: preferencia «Miniaturas en el rack» (con No, la tarjeta enseña la inicial).
    void setShowThumbnails(bool show);
    [[nodiscard]] bool showThumbnails() const noexcept
    {
        return showThumbnails_;
    }
    // ---- WS-113: ventanas flotantes de editor (persisten al volver al Rack o cambiar de modo)
    FloatingEditors& floatingEditors() noexcept
    {
        return floats_;
    }
    [[nodiscard]] int floatingCount() const noexcept
    {
        return static_cast<int>(floats_.count());
    }
    /// WS-179 (b): aviso fijo de la barra «Ventana de «X» oculta: tapaba PÁNICO». Visible mientras alguna flotante esté
    /// oculta por tapar PÁNICO, SHOW o los cues; un toque intenta recolocarla y mostrarla.
    [[nodiscard]] IconButton& panicHiddenChip() noexcept
    {
        return panicHiddenChip_;
    }
    /// Pone o quita el aviso y lo coloca a la izquierda de SHOW, sobre el estado y el contador de cortes.
    void syncPanicHiddenChip();
    /// Deja el aviso fijo justo por debajo de la capa de ayuda, por encima de cualquier otra hija (modos, paneles,
    /// capas del Rack). Se llama desde `childrenChanged`: cada `toFront`/`toBehind` de una vista de modo o panel pasa
    /// por ahí, así que nadie tiene que acordarse de llamarlo.
    void raisePanicChip();
    /// WS-179 (b), F4: zonas de pantalla (PÁNICO, SHOW, anterior/siguiente y el bloque de cue de la barra, con holgura)
    /// que ninguna flotante puede tapar. Es lo que `floatingEditors().protectedZonesProvider` consulta.
    [[nodiscard]] std::vector<juce::Rectangle<int>> protectedFloatZones();
    /// «Cerrar todas las ventanas» (paleta y panel): cierra las ventanas flotantes y avisa de cuántas. Devuelve
    /// cuántas.
    int closeAllFloatingWindows();
    /// WS-155: el ojo del Rack y de la Cadena: abre o cierra la ventana flotante de ese plugin sin cambiar de modo.
    FloatingEditors::ToggleResult toggleFloatingEditor(PluginId plugin);
    /// «+» del panel de edición: abre la biblioteca para añadir detrás de `after`; al añadir se entra en el panel del
    /// nuevo plugin con el mismo modo de origen, y al cancelar se vuelve al panel de `after`.
    void requestAddAfter(PluginId after);
    /// WS-226: «+ Añadir plugin» de la pantalla de un canal sin plugins: abre la biblioteca para añadir en ese canal;
    /// al añadir se entra en el panel del nuevo plugin y al cancelar se vuelve al estado vacío del canal.
    void requestAddInEmptyChannel(ChannelId channel);
    /// WS-092: pruebas y capturas; true mientras se espera al plugin recién añadido para entrar en su pantalla.
    [[nodiscard]] bool openOnAddPending() const noexcept
    {
        return pendingAdd_.active;
    }
    /// WS-075: disposición vigente del Rack (filas, anchos, `Hc` efectivo) y la sección de salida.
    [[nodiscard]] const RackGrid& grid() const noexcept
    {
        return grid_;
    }
    OutputSection& outputSection() noexcept
    {
        return output_;
    }
    /// ¿Hay scroll vertical? (sólo con muchos canales)
    [[nodiscard]] bool scrollsVertically() const noexcept
    {
        return grid_.scrollVertical;
    }
    /// WS-146: ¿una fila con desplazamiento horizontal y la salida fija a la derecha? (sólo en Táctil)
    [[nodiscard]] bool scrollsHorizontally() const noexcept
    {
        return grid_.scrollHorizontal;
    }
    // ---- WS-225 (a): bancos de seis faders (barra a la izquierda cuando los canales no caben en una fila) ----
    /// ¿Se ve la barra de bancos? Sin ella el Rack es el de siempre.
    [[nodiscard]] bool bankBarShown() const noexcept
    {
        return bankBarShown_;
    }
    /// ¿Se ve un banco de seis tiras (no «Todos», no sin barra)?
    /// Tiras por banco vigentes: seis, o cinco en Táctil cuando con seis el nombre no tendría sitio (WS-225 a2).
    [[nodiscard]] int bankSize() const noexcept
    {
        return bankSize_;
    }
    [[nodiscard]] bool bankMode() const noexcept
    {
        return bankMode_;
    }
    [[nodiscard]] BankBar& bankBar() noexcept
    {
        return bankBar_;
    }
    [[nodiscard]] const std::vector<Bank>& banks() const noexcept
    {
        return banks_;
    }
    /// Id del banco a la vista (el elegido, o el primero si el elegido ya no existe); vacío sin barra.
    [[nodiscard]] const std::string& selectedBankId() const noexcept
    {
        return bankId_;
    }
    /// Un toque en un banco: lo muestra y lo recuerda en `ui-prefs.json`. Vale con SHOW (no es routing).
    void selectBank(const std::string& id);
    /// Refresca el punto y la marca de cada botón con los niveles que el Rack ya recibe (30 Hz desde el temporizador;
    /// pública para pruebas con `animate = false`).
    void updateBankActivity();
    // ---- WS-225 (b): vista general de medidores («Todos») ----
    /// ¿Se ve la vista general (el banco «Todos» con barra)?
    [[nodiscard]] bool overviewMode() const noexcept
    {
        return overviewMode_;
    }
    [[nodiscard]] OverviewView& overview() noexcept
    {
        return overview_;
    }
    /// Canales que han saturado desde el último «Borrar picos» (retención en la interfaz, por canal; no va a la
    /// sesión).
    [[nodiscard]] const PeakHolds& peakHolds() const noexcept
    {
        return peaks_;
    }
    /// Anota las saturaciones con los niveles que el Rack ya recibe (30 Hz desde el temporizador, también con la vista
    /// cerrada; pública para pruebas con `animate = false`) y refresca la vista general si se ve.
    void updatePeakHolds();
    /// «Borrar picos».
    void clearPeaks();
    /// Un toque en una ficha: salta al banco del canal y resalta su tira un momento.
    void jumpToChannel(ChannelId channel);
    [[nodiscard]] ChannelId highlightedChannel() const noexcept
    {
        return highlightId_;
    }
    [[nodiscard]] juce::Component& highlightFrame() noexcept
    {
        return highlightFrame_;
    }
    /// Quita el resalte si ya pasó su tiempo (el temporizador lo llama; pública para pruebas).
    void expireHighlight(std::int64_t nowMs);
    static constexpr std::int64_t kHighlightMs = 1500;
    /// Huecos «libre» dibujados en el banco de grupo (coordenadas del contenido).
    [[nodiscard]] const std::vector<juce::Rectangle<int>>& bankHoles() const noexcept
    {
        return holes_;
    }
    /// WS-146: el viewport de las tiras (pruebas y capturas).
    [[nodiscard]] juce::Viewport& rackViewport() noexcept
    {
        return viewport_;
    }

    /// Ejecuta una acción por el mismo camino que los widgets (para capturas antes/después reproducibles, sin entrada
    /// simulada del SO). Formatos: bypass:pl1  chainbypass:ch1  mute:ch2  solo:ch3  trim:ch1:-6  move:pl2:ch3:1
    /// copy:pl1:ch2:0  remove:pl3  snap:+1  show:1  show:0 (directo, sin confirmación)  showoff:arm (primer toque de
    /// la confirmación)  showoff:confirm (segundo toque)  addch  device:Nombre  menu:pl1 (vista previa del menú del
    /// slot) menu:off  view:snapshots  view:rack  snapshot:save  snapshot:update  snapshot:select:2  snapshot:recall:2
    /// (1-based) snapshot:renameopen (abre el editor)  snapshot:rename:Nombre  snapshot:colour:3
    /// snapshot:pc:canal:programa  snapshot:pcclear  snapshot:delete (directo) snapshot:deletehold (pulsación larga de
    /// 1 s sobre "Borrar"). WS-044: view:chain  view:chain:ch3 (abre la vista Cadena, en ese canal si se da)  y
    /// chain:select:pl2  chain:menu:pl2  chain:pick:<id> (entrada del panel abierto, p. ej. remove-plugin o
    /// bus:4:post)  chain:out:in  chain:in:pl3  chain:in:pl3:sc  chain:edge:2  chain:cancel  chain:removeedge
    /// chain:tolinear  chain:addplugin  chain:zoom:1  chain:step:1
    /// chain:scroll:x:y  chain:close  chain:remove (WS-090: "Quitar bus/canal") chain:confirm:yes|no. WS-090:
    /// chmenu:ch5 (menú "..." de la tira) y chpick:remove-channel|remove-confirm|remove-keep (entrada del panel
    /// abierto). Los nodos se nombran in, pre, trim, out, plN, ndN y chN. WS-033: view:plugins view:plugins:ch2[:hueco]
    /// (modo elegir, hueco 0-based; sin él, al final)  plus:ch2 (el
    /// "(+)" de la cadena de ese canal)  y plugins:search:texto  plugins:format:VST3  plugins:vendor:Nombre
    /// plugins:category:Nombre  plugins:fav  plugins:recent  plugins:clear  plugins:tab:failed|plugins
    /// plugins:select:N (fila 1-based)  plugins:star:N  plugins:pick  plugins:channel:+1  plugins:scan  plugins:scanall
    /// plugins:cancel  plugins:retry:N  plugins:tick:segundos (avanza el escaneo simulado)  plugins:scroll:fila.in.
    /// WS-034 (desde WS-114 c, Canales › Dispositivo): view:io  io:backend:ASIO  io:pick:Volt (primer dispositivo del
    /// tipo cuyo nombre contiene el texto)  io:rate:96000  io:buffer:128  io:in:canal:fisico  io:out:canal:fisico
    /// (canal 1-based; alterna) io:loopback  io:resetxruns  io:rescan  io:scroll:px (columna izquierda). Devuelve el
    /// texto de estado resultante. WS-032: plugin:pl2 (abre la pantalla del plugin)  plugin:next  plugin:prev
    /// plugin:bypass  plugin:editor (como un toque en "Editor")  plugin:generic  plugin:pin  plugin:close
    /// plugin:set:N:0.7 (parámetro N, 1-based entre los visibles, valor 0..1)  plugin:default:N  plugin:text:N:55
    /// plugin:edit:N (abre el campo de texto) plugin:scroll:px  y replace:pl2 (biblioteca en modo sustituir). WS-061:
    /// view:settings (Ajustes, si la app la monta). WS-075: card:pl2 (un toque en la tarjeta: despliega o pliega su
    /// mini-panel, o abre la pantalla) panel:open (el mini-panel de la primera tarjeta de cada tira) panel:close
    /// pin:pl2 (fijar o soltar en la tira) output (un toque en la sección de salida). WS-114 (b): mode:rack
    /// mode:chain[:ch3] mode:cues mode:channels mode:mapping (como una pulsación en la franja de modos o una
    /// tecla), `view:*` sigue valiendo como alias de `mode:*` y `layer:close` cierra la capa abierta (Esc o Atrás).
    /// WS-114 (d), con el modo Mapping a la vista: mapping:filter:texto  mapping:source:pc|cc|note|key|remote|all
    /// mapping:channel:ch2|all  mapping:unassigned:0|1  mapping:learn:<fila>  mapping:remove:<fila>  mapping:key:<fila>
    /// (empieza la captura de tecla)  mapping:chord:ctrl+F5 (la pulsación de la captura, sin entrada del SO)
    /// mapping:reassign  mapping:tick:N (avanza N veces el motor simulado)  mapping:add  mapping:range:<fila>. La fila
    /// es su id: sn2:pc, sn2:key, panic, bd3.
    /// WS-114 (c), con el modo Canales a la vista: channels:tab:device|channels  channels:select:ch2
    /// channels:rename:Nombre channels:renameopen  channels:entry:texto (escribe en el campo abierto y lo acepta)
    /// channels:entrycancel channels:colour:5 (muestra 1 a 12) | channels:colour:#E0A030  channels:customopen
    /// channels:trim:+1|-1|reset channels:mute  channels:solo  channels:in:N  channels:out:N (canal físico, alterna)
    /// channels:move:-1|+1 channels:add  channels:addbus  channels:remove  channels:confirm:yes|no  channels:chain
    /// channels:scroll:px channels:tick:N (avanza el motor simulado). `view:io` abre Canales › Dispositivo,
    /// `view:channels` y `mode:channels` abren la lista; las acciones `io:*` siguen valiendo y actúan sobre
    /// Dispositivo.
    std::string runAction(const juce::String& action);

    /// Pantalla principal visible (WS-059). Plugins = biblioteca; PluginScreen = plugin a pantalla completa.
    enum class MainView
    {
        Rack,
        Chain,
        Snapshots,
        Io, ///< WS-114 (c): Canales › Dispositivo (la antigua pantalla I/O)
        Plugins,
        PluginScreen,
        Mapping, ///< WS-114 (d): modo Mapping
        Channels ///< WS-114 (c): modo Canales, subpestaña Canales (lista + ficha)
    };
    [[nodiscard]] MainView currentView() const noexcept;
    /// Cambia de pantalla cerrando la que estuviera abierta (también la del plugin). Chain abre el primer canal "grafo"
    /// (o el que ya tenía); Plugins abre la biblioteca en modo explorar.
    void showView(MainView view);
    /// "Ir a canal": vuelve al Rack y desplaza la columna del canal hasta dejarla visible.
    void revealChannel(ChannelId channel);
    /// WS-114 (b): estado de navegación (modo de origen y capa), ver ModeNav.h.
    [[nodiscard]] const ModeNav& nav() const noexcept
    {
        return nav_;
    }
    [[nodiscard]] Mode currentMode() const noexcept
    {
        return nav_.mode;
    }
    /// Pulsar un modo de la franja o su tecla. Cierra la capa abierta (con `editor.hide`, nunca `editor.close`).
    /// Los cinco modos existen desde WS-114 (c). Con SHOW todos los modos se
    /// pueden abrir (ADR-0012 decisión 5).
    void showMode(Mode mode);
    /// Esc o Atrás: cierra la capa abierta (panel de plugin o cajón de la biblioteca) y vuelve al modo de origen. false
    /// si no había capa.
    bool closeLayer();
    /// Ajustes es una capa de la ventana (AppShell): sólo se anota para resaltar su icono en la franja.
    void setSettingsOpen(bool open);
    /// CA-b7: una capa de la app (Ajustes, paleta, emparejado, diálogo de cierre) se dibuja sobre el panel de plugin.
    /// Oculta el editor del hueco con `editor.hide` mientras dure y lo restaura con `editor.show` y el hueco
    /// recalculado.
    void setEditorCovered(bool covered);
    [[nodiscard]] bool editorCovered() const noexcept
    {
        return editorCovered_;
    }
    /// Preferencia «Barra de modos compacta (sólo iconos)» (WS-114 b): mismo alto, sin rótulos.
    void setCompactModeBar(bool compact);
    [[nodiscard]] bool compactModeBar() const noexcept
    {
        return modeBar_.compact();
    }
    /// Alto de la franja de modos.
    [[nodiscard]] int modeBarHeight() const noexcept
    {
        return modeBar_.getHeight();
    }
    /// Texto breve que confirma lo que el usuario acaba de hacer: WS-253 (a) ya no se muestra (el control ya lo dice);
    /// es la entrada única de las confirmaciones (`confirm`).
    void announce(const juce::String& text)
    {
        confirm(text);
    }
    /// El botón "⌘" de la franja de modos pidió la paleta de comandos.
    std::function<void()> onPaletteRequested;
    /// WS-037 (b): el icono "Ajustes" de la franja de modos. La app abre la pantalla de Ajustes; si nadie lo conecta,
    /// el botón avisa de que la vista aún no está disponible.
    std::function<void()> onSettingsRequested;
    /// WS-114 (d): «Ajustes › MIDI» del modo Mapping: la app abre Ajustes en la sección MIDI (dispositivo de entrada).
    std::function<void()> onMidiSettingsRequested;
    /// Sólo para pruebas y capturas: se llama con la pantalla del plugin recién creada, ANTES de que entre en el primer
    /// plugin, para configurarla (pantalla virtual, sin primer plano, apertura automática desactivada hasta pasar las
    /// guardas de ventanas del proyecto).
    std::function<void(PluginScreen&)> onPluginScreenCreated;
    /// WS-114 (b): pulsar el icono de Ajustes con la pantalla abierta la cierra.
    std::function<void()> onSettingsCloseRequested;
    /// WS-114 (b): se va a cambiar de modo por la franja o una tecla (la app cierra Ajustes, que cubre el contenido).
    std::function<void()> onBeforeModeChange;
    /// WS-087: "Carpetas…" de la barra de escaneo de la biblioteca; la app abre Ajustes › Plugins.
    std::function<void()> onPluginFoldersRequested;
    /// WS-051 (b): "Guardar como…" del informe de diagnóstico en I/O. La app abre el diálogo nativo (sólo desde el
    /// clic).
    std::function<void()> onSaveDiagnosticsAs;
    /// WS-128: hueco del editor nativo acoplado (coordenadas de esta vista) mientras el panel lo tiene a la vista o
    /// abriéndose; `nullopt` sin editor acoplado. Los avisos se apartan de él.
    [[nodiscard]] std::optional<juce::Rectangle<int>> dockedEditorGap() const;
    /// WS-154: ayuda emergente y modo ayuda («?» de la franja de modos). La burbuja es un componente de esta vista.
    HelpLayer& helpLayer() noexcept
    {
        return help_;
    }
    [[nodiscard]] bool helpMode() const noexcept
    {
        return help_.mode();
    }
    void setHelpMode(bool on)
    {
        help_.setMode(on);
    }
    /// WS-153 (fase c): panel de cortes de audio (capa hija; lo abre el contador de la barra superior).
    CortesPanel& cutsPanel() noexcept
    {
        return cutsPanel_;
    }
    /// Abre el panel si está cerrado y lo cierra si está abierto (lo que hace el toque en el indicador). Con la parte
    /// de avisos activada (la ventana principal), abre «Avisos» si hay avisos (o el audio no da medida) y «Historial de
    /// cortes» si no: lo que enciende el indicador.
    void toggleCutsPanel();
    // ---- WS-253 (a), ronda 4 (N7 = Q): el indicador único «N cortes · M avisos» y el panel de avisos y cortes
    /// Lo que cuentan los avisos (el indicador lo enseña y decide qué parte abre). La ventana lo pone al día.
    void setAlerts(const AlertsState& state);
    [[nodiscard]] const AlertsState& alertsState() const noexcept
    {
        return alertsState_;
    }
    /// Activa la parte «Avisos» del panel (la ventana principal lo hace al construirse).
    void enableAlertsPart(bool enabled);
    /// Las filas de la lista de avisos (a la vista cuando está la parte «Avisos»).
    void setAlertRows(std::vector<NoticePanelRow> rows);
    /// Abre el panel en la parte «Avisos» aunque el indicador no cuente cortes; si ya está abierto, sólo cambia de
    /// parte.
    void openAlertsPart();
    /// Se tocó el botón de la fila de la lista de avisos (la clave del aviso).
    std::function<void(const std::string&)> onAlertAction;
    /// Una parte del panel pasa a verse («avisos», «cortes» o una aportada) y el panel se cerró.
    std::function<void(const std::string&)> onPanelShown;
    std::function<void()> onPanelClosed;
    /// WS-190 (b): abre el panel de cortes en la pestaña `tabId` ("" o «cortes» = la de core) aunque el contador no se
    /// vea; si ya está abierto, sólo cambia de pestaña. Es lo que hace `ExtensionContext::openCutsPanel`.
    void openCutsPanelOn(std::string_view tabId);
    /// WS-190 (b): el registro de las extensiones de la interfaz que entregó la app. @thread main
    [[nodiscard]] ext::ExtensionRegistry& extensions() noexcept
    {
        return *extensions_;
    }
    /// Registra la ayuda de las extensiones, les llama a `attach` y reparte sus pestañas. Lo llama la shell al terminar
    /// de construirse (o el propio Rack si no hay shell). Idempotente.
    void attachExtensions();
    /// Vuelve a resolver las pestañas aportadas (cambió la disponibilidad de alguna extensión).
    void refreshExtensions();
    /// WS-269: cambió la disponibilidad de alguna extensión (las pestañas ya se rehicieron). @thread main
    std::function<void()> onExtensionsChanged;
    /// WS-353 (c): cada cambio de la fuente, tras las extensiones y antes del reparto del Rack (la shell se lo pasa a
    /// la capa aportada que tenga abierta; la fuente sólo admite un oyente).
    std::function<void(const RackChange&)> onSourceChange;
    /// Cierra el panel de cortes (la ventana lo llama al abrir una capa suya: paleta, Ajustes, emparejado, cierre).
    void closeCutsPanel()
    {
        cutsPanel_.close();
    }
    /// WS-253 (a): la línea de motivo de la franja de modos (modelo; pruebas y capturas).
    [[nodiscard]] const ReasonLine& reasonLine() const noexcept
    {
        return reason_;
    }
    /// WS-253 (a): el motivo de «esto no se puede» o una pista de gesto, en la línea de la franja de modos (se borra
    /// sola a los pocos segundos). Si hace nada que un control tocado hace un instante, ese control se marca un
    /// momento. Un mismo texto repetido no se apila ni parpadea.
    void showReason(const juce::String& text, ReasonKind kind = ReasonKind::Error);
    /// WS-253 (a): avanza el reloj de la línea de motivo y del realce (el temporizador lo llama; la ventana y las
    /// pruebas, con su propio reloj).
    void tickReason(std::int64_t nowMs);
    /// WS-253 (a): reparte un texto de una vista interna según su clase (`channelFor`): confirmación = no se muestra,
    /// error de orden o pista = línea de motivo, suceso o fallo = `onEvent` (la lista de avisos).
    void routeNotice(const juce::String& text, NoticeClass cls);
    /// WS-253 (a): un suceso que el usuario no provocó (ventana flotante movida o cerrada por el motor…); la ventana lo
    /// lleva a la lista de avisos. Sin ventana que lo escuche, sale en la línea de motivo. `affectsSound` = fallo
    /// (rojo).
    std::function<void(const std::string& text, bool affectsSound)> onEvent;
    /// WS-253 (a), PUNTO ÚNICO de las confirmaciones: lo que el usuario acaba de hacer y ya ve en pantalla («Canal en
    /// mute», «Cable creado»). Hoy no se muestra en ningún sitio; la parte b de WS-253 decidirá aquí, familia por
    /// familia, las excepciones (p. ej. «Informe guardado en…», que va a la lista de avisos).
    void confirm(const juce::String& text);
    /// Para pruebas y capturas: lo que ha producido el Rack para el usuario (los últimos 256): cada motivo que SALIÓ en
    /// la línea (`shown`) y cada confirmación descartada (`!shown`). Un motivo repetido mientras sigue a la vista no
    /// cuenta.
    struct NoticeRecord
    {
        std::string text;
        FloatNoticeKind kind = FloatNoticeKind::Info; ///< Info = confirmación; Error o Warning = motivo
        bool shown = false;                           ///< salió en la línea de motivo
    };
    [[nodiscard]] const std::vector<NoticeRecord>& noticeTrace() const noexcept
    {
        return noticeTrace_;
    }
    /// WS-253 (a): qué componente se tocó último (lo anota `mouseDown`; público para pruebas). Si poco después sale un
    /// motivo, ese control se marca un instante.
    void notePressed(juce::Component* component) noexcept
    {
        lastPressed_ = component;
        lastPressedMs_ = juce::Time::getMillisecondCounter();
    }
    /// WS-253 (a): un control se marca un instante (rectángulo en coordenadas de esta vista) y cuándo acaba.
    [[nodiscard]] juce::Rectangle<int> flashBounds() const noexcept
    {
        return flash_.getBounds();
    }
    [[nodiscard]] bool flashVisible() const noexcept
    {
        return flash_.isVisible();
    }
    RackModeBar& modeBar() noexcept
    {
        return modeBar_;
    }

    /// WS-114 (d): modo Mapping (la tabla de lo que dispara cosas). Vale con SHOW (sólo lectura). Como cualquier cambio
    /// de vista, oculta el editor de un plugin a pantalla completa.
    void showMapping(bool show);
    bool mappingVisible() const noexcept
    {
        return mapping_ != nullptr && mapping_->isVisible();
    }
    MappingView* mappingView() noexcept
    {
        return mapping_.get();
    }

    /// Abre o cierra la pantalla de snapshots (WS-035); el Rack queda debajo, con su estado.
    void showSnapshots(bool show);
    bool snapshotsVisible() const noexcept
    {
        return snapshots_ != nullptr && snapshots_->isVisible();
    }
    SnapshotsView* snapshotsView() noexcept
    {
        return snapshots_.get();
    }

    /// Dispositivo (WS-034, WS-114 c). El enumerador de dispositivos se inyecta (el real en la app, uno falso en las
    /// pruebas); sin él la lista de dispositivos queda vacía y el resto trabaja contra la fuente.
    void setDeviceScanner(std::shared_ptr<DeviceScanner> scanner);
    /// WS-114 (c): la pantalla I/O desapareció como vista propia; es la subpestaña Dispositivo de Canales.
    /// `showIo(true)` abre Canales › Dispositivo y `showIo(false)` oculta el modo Canales (como cualquier cambio de
    /// vista).
    void showIo(bool show);
    /// Modo Canales (WS-114 c). `tab` nulo = la subpestaña que ya tenía. Vale con SHOW (patch, dispositivo y estructura
    /// quedan bloqueados). Como cualquier cambio de vista, oculta el editor de un plugin a pantalla completa.
    void showChannels(bool show, std::optional<ChannelsTab> tab = std::nullopt);
    bool channelsVisible() const noexcept
    {
        return channels_ != nullptr && channels_->isVisible();
    }
    ChannelsView* channelsView() noexcept
    {
        return channels_.get();
    }
    /// Canales › Dispositivo a la vista.
    bool ioVisible() const noexcept
    {
        return channelsVisible() && channels_->tab() == ChannelsTab::Device;
    }
    IoView* ioView() noexcept
    {
        return channels_ != nullptr ? channels_->deviceView() : nullptr;
    }
    /// Vista Cadena/Grafo (WS-044). Sin canal, conserva el que tenía (el primero la primera vez).
    void showChain(bool show, ChannelId channel = {});
    /// "+ Plugin" de la vista Cadena: abre la biblioteca en modo elegir (canal y hueco al final de su cadena); al
    /// elegir o salir vuelve a la vista Cadena. WS-203: `place` = «+ Rama en paralelo» / «+ Plugin detrás» del menú de
    /// un nodo; en un canal lineal «detrás» se traduce en un hueco.
    void requestAddPluginFromChain(ChannelId channel, std::optional<PluginPlace> place = std::nullopt);
    /// WS-163 (c): «+ Bus de efecto» de la columna de la Cadena: abre la biblioteca en modo «bus de efecto nuevo desde
    /// `channel`» (tocar un plugin crea bus, plugin y envío en una orden); al elegir o salir vuelve a la Cadena.
    void requestEffectBusFromChain(ChannelId channel);
    /// "Abrir" de la vista Cadena: pantalla del plugin; al cerrarla vuelve a la vista Cadena.
    void openPluginFromChain(PluginId plugin);
    /// La Cadena es la pantalla activa. Con el cajón de la biblioteca abierto sobre ella (CA-b6 de WS-114 b) la Cadena
    /// se sigue viendo detrás, pero la pantalla activa es la biblioteca: `chainVisible()` da false (como en WS-044 b) y
    /// `chainShown()` true.
    bool chainVisible() const noexcept
    {
        return chainShown() && !pluginsVisible();
    }
    /// El componente de la Cadena está a la vista (también detrás del cajón de la biblioteca).
    bool chainShown() const noexcept
    {
        return chain_ != nullptr && chain_->isVisible();
    }
    ChainView* chainView() noexcept
    {
        return chain_.get();
    }
    /// Biblioteca de plugins (WS-033). Sin ella, el "(+)" de un slot conserva el comportamiento antiguo (plugin de
    /// relleno). `prefsDir` = carpeta donde guardar favoritos y recientes; vacía = sólo en memoria (pruebas, capturas).
    void setPluginLibrary(IPluginLibrarySource* library, std::filesystem::path prefsDir = {});
    /// WS-087: la biblioteca y sus preferencias (carpetas de escaneo) para Ajustes; nullptr si no hay biblioteca. Los
    /// punteros valen hasta el siguiente `setPluginLibrary`.
    [[nodiscard]] IPluginLibrarySource* pluginLibrary() noexcept
    {
        return library_;
    }
    [[nodiscard]] LibraryPrefs* libraryPrefs() noexcept
    {
        return prefs_.get();
    }
    /// Abre la biblioteca. Con `target` es el modo elegir (canal y hueco); sin él, el modo explorar. WS-078: es un
    /// cajón que entra por la derecha entre las barras; el Rack sigue visible detrás y sus tiras aceptan soltar un
    /// plugin de la biblioteca.
    void showPlugins(bool show, std::optional<PluginLibraryView::PickTarget> target = std::nullopt);
    /// WS-229 (a): la biblioteca abierta desde la pantalla de plugin («+ Plugin» de la cadena, «+ Añadir plugin» del
    /// canal vacío) es un lateral derecho dentro de la misma pantalla, que no se cierra ni se pasa por el Rack.
    [[nodiscard]] bool librarySideOpen() const noexcept
    {
        return librarySide_;
    }
    void closeLibrarySide(bool restoreEditor = true);
    /// WS-078: ¿se ve el Rack (las tiras)? Con el cajón de la biblioteca abierto sigue visible; Snapshots, I/O, Cadena
    /// y la pantalla de plugin lo tapan.
    [[nodiscard]] bool rackVisible() const noexcept
    {
        return viewport_.isVisible();
    }
    /// WS-078: dónde queda el cajón de la biblioteca (derecha del área central, entre las barras).
    [[nodiscard]] juce::Rectangle<int> drawerBounds() const;
    /// WS-078: «Reducir movimiento»: sin transición de 120 ms al abrir el cajón. Por defecto No.
    void setReduceMotion(bool reduce) noexcept
    {
        reduceMotion_ = reduce;
    }
    [[nodiscard]] bool reduceMotion() const noexcept
    {
        return reduceMotion_;
    }
    bool pluginsVisible() const noexcept
    {
        return plugins_ != nullptr && plugins_->isVisible();
    }
    PluginLibraryView* pluginsView() noexcept
    {
        return plugins_.get();
    }
    /// Pantalla del plugin a pantalla completa (WS-032). Con `show = false` oculta el editor nativo si estaba abierto.
    /// WS-226: con `emptyChannel` válido y sin `plugin`, la pantalla del canal sin plugins («Sin plugins»).
    void showPluginScreen(bool show, PluginId plugin = {}, ChannelId emptyChannel = {});
    bool pluginScreenVisible() const noexcept
    {
        return screen_ != nullptr && screen_->isVisible();
    }
    PluginScreen* pluginScreen() noexcept
    {
        return screen_.get();
    }
    /// "Reemplazar" del menú del slot: abre la biblioteca en modo elegir con destino "sustituir slot".
    void requestReplacePlugin(PluginId plugin);
    /// Lo que hace el "(+)" de un canal: abre la biblioteca en modo elegir (o el relleno antiguo sin biblioteca).
    void requestAddPlugin(ChannelId channel);
    /// WS-209 (a), WS-225 (a2): el nombre del canal en la cabecera de la tira (botón de edición). Abre la pantalla de
    /// plugin del canal en el último plugin tocado (o el primero); en un canal vacío (WS-226), la misma pantalla en
    /// estado vacío («Sin plugins» con «+ Añadir plugin»).
    void openChannelPanel(ChannelId channel);
    /// WS-209 (a): anota `plugin` como el último tocado de su canal.
    void touchPlugin(PluginId plugin);
    [[nodiscard]] const LastTouchedPlugins& lastTouched() const noexcept
    {
        return lastTouched_;
    }
    /// ¿Hay una enumeración o una descripción de dispositivos en curso? (las capturas esperan a que acabe)
    bool busy() const noexcept
    {
        const auto* io = channels_ != nullptr ? channels_->deviceView() : nullptr;
        return io != nullptr && (io->scanning() || io->describePending());
    }

    int columnCount() const noexcept
    {
        return static_cast<int>(columns_.size());
    }
    RackTopBar& topBar() noexcept
    {
        return top_;
    }
    /// WS-081: vista previa del recall. Con `on` marca en las columnas lo que cambiaría al saltar `delta` snapshots
    /// (-1/+1) desde el activo, sin enviar nada; con `!on` quita las marcas. La barra superior la dispara con la
    /// pulsación larga de ◀/▶ o el ratón encima.
    void previewSnapshot(int delta, bool on);
    bool previewing() const noexcept
    {
        return previewDelta_ != 0;
    }
    /// WS-090: menú "..." de la tira de un canal (panel propio) y su confirmación de "Quitar bus/canal".
    void openChannelMenu(ChannelId channel);
    /// Elige una entrada del panel abierto ("remove-channel", "remove-confirm", "remove-keep"). false si no hay panel o
    /// la entrada no existe.
    bool chooseChannelMenuEntry(const std::string& id);
    void closeChannelMenu();
    bool channelMenuOpen() const noexcept
    {
        return choice_ != nullptr && choice_->isVisible();
    }
    // ---- WS-204: «Key desde…» del menú del slot (la misma lista que la celda «KEY» de la Cadena)
    /// WS-205: «Va a» de la ruta de salida del pie de la tira: la lista de patch de salida del canal. Elegir una opción
    /// manda UNA orden `channel.set {out}`; con SHOW sale atenuada y tocarla explica el bloqueo.
    void openRouteMenu(ChannelId channel);
    bool chooseRouteMenuEntry(const std::string& id);
    void installPatchRejectedListener();   ///< QA de WS-166 (a)
    void beginNewGroup(ChannelId channel); ///< WS-166 (a): «+ Nuevo grupo…» pide el nombre y crea el grupo
    void closeRouteMenu();
    [[nodiscard]] bool routeMenuOpen() const noexcept
    {
        return routePanel_ != nullptr && routePanel_->isVisible();
    }
    [[nodiscard]] ChainChoicePanel* routeMenuPanel() noexcept
    {
        return routePanel_.get();
    }
    void openKeyMenu(PluginId plugin);
    bool chooseKeyMenuEntry(const std::string& id);
    void closeKeyMenu();
    [[nodiscard]] bool keyMenuOpen() const noexcept
    {
        return keyPanel_ != nullptr && keyPanel_->isVisible();
    }
    [[nodiscard]] ChainChoicePanel* keyMenuPanel() noexcept
    {
        return keyPanel_.get();
    }
    // ---- WS-083: copiar la cadena de un canal y plantillas de canal (src/RackTemplates.cpp). Todo pasa por comandos
    // de IRackSource: `plugin.copy` uno a uno, `chain.exportRfx` (con estado) y `chain.importRfx`.
    /// Plantillas del usuario (carpeta `<datos>/templates`); nullptr sin biblioteca.
    [[nodiscard]] TemplateStore* templateStore() noexcept
    {
        return templates_.get();
    }
    /// «⋯ › Copiar cadena a…» ya con origen y destino elegidos: comprueba, pregunta «Añadir al final» / «Reemplazar» si
    /// el destino tiene plugins y copia. true si empezó (o quedó esperando una respuesta en el panel).
    bool beginCopyChain(ChannelId from, ChannelId to);
    /// «⋯ › Guardar como plantilla…»: abre el panel de nombre y descripción.
    bool beginSaveTemplate(ChannelId channel);
    /// «Aplicar plantilla» (menú del canal o cajón): comprueba, avisa de plugins ausentes, pregunta el modo y aplica.
    bool beginApplyTemplate(const std::string& name, ChannelId channel);
    /// Ajustes cambió plantillas o colecciones: el cajón se vuelve a leer.
    void templatesChanged();
    /// WS-320: reloj (ms) del flujo de plantillas y copia de cadena, para sus plazos. Por defecto el contador de
    /// milisegundos de JUCE; una prueba inyecta uno propio. Vacío = el predeterminado.
    void setFlowClock(std::function<std::int64_t()> clock)
    {
        flowClock_ = std::move(clock);
    }
    [[nodiscard]] bool templateFlowActive() const noexcept
    {
        return flow_.step != FlowStep::Idle || save_.active;
    }
    [[nodiscard]] TextEntryPanel* templateEntryPanel() noexcept
    {
        return entry_.get();
    }
    // ---- WS-076: arrastrar y soltar, teclado equivalente y deshacer (una entrada) ----
    /// Ejecuta un soltar ya decidido por la zona (pregunta antes si es Táctil entre tiras o si reemplaza).
    void applyDrop(const CardZone::DropRequest& request);
    /// Ctrl+↑/↓ dentro de la tira y Ctrl+←/→ a la tira vecina.
    bool moveByKeyboard(PluginId plugin, MoveDir dir);
    /// Deshace la última operación de rack (mover o copiar). false si no hay o ya no se puede (con motivo en la barra).
    bool undoLastOperation();
    [[nodiscard]] bool hasUndo() const noexcept
    {
        return !undo_.empty();
    }
    [[nodiscard]] std::string undoText() const
    {
        return undoLabel(undo_);
    }
    bool chooseDropEntry(const std::string& id);
    bool dropPanelOpen() const noexcept
    {
        return dropPanel_ != nullptr && dropPanel_->isVisible();
    }
    ChainChoicePanel* dropPanel() noexcept
    {
        return dropPanel_.get();
    }
    bool keyPressed(const juce::KeyPress& key) override;

    ChainChoicePanel* channelMenuPanel() noexcept
    {
        return choice_.get();
    }
    ChannelColumn* column(int index)
    {
        return columns_[static_cast<std::size_t>(index)].get();
    }

    void paint(juce::Graphics&) override;
    void resized() override;
    void childrenChanged() override;   // WS-179 (b): reordena el aviso fijo tras cada cambio de orden Z
    void visibilityChanged() override; // WS-234: si el Rack se oculta, la pantalla de plugin suelta su editor
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;

private:
    void createPluginsView(); // WS-229 (a): crea la biblioteca (una sola vez)
    void openLibrarySide(PluginLibraryView::PickTarget target);
    juce::Rectangle<int> libraryBounds() const; // cajón del Rack o lateral de la pantalla de plugin
    class Content : public juce::Component
    {
    public:
        std::function<void(juce::Graphics&)> painter; ///< WS-225 (a): los huecos «libre» del banco de grupo
        void paint(juce::Graphics& g) override
        {
            if (painter)
                painter(g);
        }
    };
    void pushPrefsToColumns();
    void saveChannelCollapsed(bool collapsed); ///< WS-209 (c): guarda `pluginChannelCollapsed`
    void saveFaderSize(bool touch, int size);  ///< WS-219 (a): guarda `pluginFaderSize` en `ui-prefs.json`
    void saveSideCollapsed(bool collapsed);    ///< WS-209 (c): guarda `pluginSideCollapsed` en `ui-prefs.json`
    void saveChainThumbnails(bool on);         ///< WS-210: guarda el botón «Miniaturas» de la Cadena en `ui-prefs.json`

    void timerCallback() override;
    void applyStyle();
    void onSourceChanged(const RackChange& change);
    void rebuildColumns();
    void updateColumn(std::size_t index);
    void applyPreview();
    int previewDelta_ = 0; ///< WS-081: 0 = sin vista previa; -1/+1 = hacia qué vecino del activo
    void layoutContent();
    /// Área bajo las barras superior y de modos (donde viven el Rack y las demás vistas).
    [[nodiscard]] juce::Rectangle<int> rackArea() const;
    void report(CommandResult result, const juce::String& okText = {}, bool reasonAlreadySaid = false);
    /// Camino heredado por tipo: Info = confirmación (`confirm`, no se muestra); Error o Warning = motivo
    /// (`showReason`).
    void showStatus(const juce::String& text, FloatNoticeKind kind = FloatNoticeKind::Info);
    void markTouched(); ///< WS-253 (a): marca un instante el último control tocado, si fue hace poco
    void trace(const juce::String& text, FloatNoticeKind kind, bool shown);
    /// WS-153 (c): el estado y el dispositivo que el panel de cortes necesita, sacados de la fuente.
    void syncCutsPanel();
    void openCutsPanel(std::string_view tabId = {});
    class DefaultExtensionContext;
    [[nodiscard]] juce::Rectangle<int> cutsAnchor() const;

    void handleDrop(PluginId plugin, ChannelId from, ChannelId to, int gap, bool copy);
    void dragOperationStarted(const juce::DragAndDropTarget::SourceDetails& details) override;
    void dragOperationEnded(const juce::DragAndDropTarget::SourceDetails& details) override;
    bool runLibraryDrop(const CardZone::DropRequest& request); ///< WS-078: añadir o reemplazar desde la biblioteca
    bool runRackOperation(DropAction action, PluginId plugin, ChannelId to, int gap, PluginId target);
    void closeDropPanel();
    void wireDropCallbacks(ChannelColumn& column);
    void showMenuPreview(PluginId plugin);
    void syncScreens();
    std::string runChainAction(const juce::StringArray& parts);
    std::string runPluginsAction(const juce::StringArray& parts);
    std::string runMappingAction(const juce::String& sub, const juce::String& arg);  ///< WS-114 (d)
    std::string runChannelsAction(const juce::String& sub, const juce::String& arg); ///< WS-114 (c)
    std::string runPluginScreenAction(const juce::StringArray& parts);
    void leavePluginScreen();

    IRackSource& source_;
    Density density_;
    Theme theme_;
    bool animate_;
    BacklineDSPLookAndFeel laf_;

    RackTopBar top_;
    bool raisingChip_ = false;   ///< evita la recursión de `raisePanicChip`
    IconButton panicHiddenChip_; ///< WS-179 (b): aviso fijo junto a PÁNICO mientras haya una ventana oculta por taparlo
    RackModeBar modeBar_;        ///< WS-114 (b): franja de modos bajo la barra superior (sustituye a la barra inferior)
    ModeNav nav_;                ///< WS-114 (b): modo de origen y capa (sustituye a `chainReturn_`)
    bool settingsOpen_ = false;
    bool editorCovered_ = false; ///< CA-b7: hay una capa de la app sobre el panel de plugin
    ReasonLine reason_;          ///< WS-253 (a): línea de motivo (el modelo; la pinta la franja de modos)
    /// WS-253 (a): realce breve del control tocado cuando algo «no se puede». No intercepta toques y no lleva texto.
    class TouchFlash : public juce::Component
    {
    public:
        TouchFlash()
        {
            setInterceptsMouseClicks(false, false);
        }
        juce::Colour colour = juce::Colours::red;
        float radius = 6.0f;
        void paint(juce::Graphics& g) override
        {
            g.setColour(colour);
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), radius, 2.0f);
        }
    };
    TouchFlash flash_;
    std::vector<NoticeRecord> noticeTrace_;
    juce::Component::SafePointer<juce::Component> lastPressed_; ///< último componente con el ratón o el dedo abajo
    juce::uint32 lastPressedMs_ = 0;
    std::int64_t flashUntilMs_ = 0;
    HelpLayer help_{*this}; ///< WS-154: burbuja de ayuda y modo ayuda (se añade sola como hija)
    /// WS-190 (b): se declaran ANTES que el panel de cortes para que se destruyan DESPUÉS de sus vistas aportadas.
    std::unique_ptr<ext::ExtensionRegistry> extensions_;
    std::unique_ptr<ext::ExtensionContext> ownExtensionContext_;
    ext::ExtensionContext* extensionContext_ = nullptr;
    AlertsState alertsState_; ///< WS-253 (a), ronda 4: la parte de avisos del indicador
    CortesPanel cutsPanel_;   ///< WS-153 (c): panel de cortes de audio (capa; PÁNICO queda por encima de su cortina)
    std::uint32_t lastCutsTickMs_ = 0;
    juce::Viewport viewport_;
    Content content_;
    std::unique_ptr<SlotMenuPreview> menuPreview_;
    std::unique_ptr<SnapshotsView> snapshots_;
    std::unique_ptr<MappingView> mapping_;   ///< WS-114 (d)
    std::unique_ptr<ChannelsView> channels_; ///< WS-114 (c): incluye Dispositivo (antes `io_`)
    std::unique_ptr<ChainView> chain_;
    std::unique_ptr<ChainChoicePanel> choice_;     ///< WS-090: menú de la tira y confirmación de quitar
    ChannelId choiceChannel_;                      ///< canal al que se refiere el panel abierto
    std::unique_ptr<ChainChoicePanel> keyPanel_;   ///< WS-204: «Key desde…» del menú del slot
    PluginId keyTarget_;                           ///< plugin al que se refiere `keyPanel_`
    std::unique_ptr<ChainChoicePanel> routePanel_; ///< WS-205: «Va a» de la ruta de la tira
    ChannelId routeTarget_;                        ///< canal al que se refiere `routePanel_`
    std::function<void()> pendingRouteApply_; ///< WS-166 (b): lo que hace «Cambiar» en el aviso de latencia de «Va a»
    std::unique_ptr<ChainChoicePanel> dropPanel_; ///< WS-076: «Mover / Copiar» (Táctil) y «¿Sustituir…?»
    CardZone::DropRequest pendingDrop_;
    RackUndo undo_; ///< WS-076: la última operación de rack (mover o copiar)
    IPluginLibrarySource* library_ = nullptr;
    std::unique_ptr<LibraryPrefs> prefs_; ///< antes que plugins_: la vista guarda una referencia
    std::unique_ptr<PluginLibraryView> plugins_;
    /// WS-123: dueño de las ventanas de editor y mitigación «soltar y recuperar». Antes que `screen_` y `floats_`: se
    /// destruye después de ellos (se dan de baja como oyentes).
    std::unique_ptr<EditorOwnership> ownership_;
    std::unique_ptr<PluginScreen> screen_;
    LastTouchedPlugins
        lastTouched_; ///< WS-209 (a): último plugin tocado de cada canal (lo que abre el nombre del canal)
    std::shared_ptr<DeviceScanner> scanner_;
    std::vector<std::unique_ptr<ChannelColumn>> columns_;
    OutputSection output_; ///< WS-075: sección de salida (a la derecha de las tiras)
    RackGrid grid_;        ///< WS-075: última disposición
    bool scrollH_ = false; ///< WS-146: la salida cuelga de la vista y el viewport es más estrecho
    // ---- WS-225 (a) ----
    BankBar bankBar_;         ///< barra de bancos a la izquierda (sólo si los canales no caben en una fila)
    std::vector<Bank> banks_; ///< los bancos vigentes (se recalculan en cada reparto)
    std::string bankWanted_;  ///< el banco que eligió el usuario (de `ui-prefs.json`); puede ya no existir
    std::string bankId_;      ///< el que se ve: `bankWanted_` si existe, si no el primero
    bool bankBarShown_ = false;
    int bankSize_ = kBankSize; ///< WS-225 (a2)
    bool bankMode_ = false;    ///< un banco de seis tiras (no «Todos»)
    std::vector<juce::Rectangle<int>> holes_;
    // ---- WS-225 (b) ----
    class HighlightFrame : public juce::Component
    {
    public:
        HighlightFrame()
        {
            setInterceptsMouseClicks(false, false);
        }
        juce::Colour colour = juce::Colours::orange;
        void paint(juce::Graphics& g) override
        {
            g.setColour(colour);
            g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.5f), 8.0f, 3.0f);
        }
    };
    void refreshOverview();
    void syncPeakSession();
    void positionHighlight();
    OverviewView overview_;
    PeakHolds peaks_;
    std::string peakSession_; ///< `session.id` con el que se anotaron los picos retenidos
    bool overviewMode_ = false;
    ChannelId highlightId_;
    std::int64_t highlightUntilMs_ = 0;
    HighlightFrame highlightFrame_;
    std::map<std::string, BankActivityHold> bankHold_;
    std::unique_ptr<UiPrefs> uiPrefs_; ///< WS-075: fijados (y el resto de `ui-prefs.json`, que no se toca)
    bool reduceMotion_ = false;        ///< WS-078
    bool showThumbnails_ = true;       ///< WS-073
    FloatingEditors floats_;           ///< WS-113
    juce::uint32 lastFloatPollMs_ = 0;
    /// WS-113: a dónde se vuelve tras abrir la biblioteca desde el «+» del panel.
    struct PanelReturn
    {
        bool active = false;
        PluginId plugin;          ///< panel al que se vuelve si se cancela
        ChannelId channel;        ///< WS-226: sin `plugin`, el canal vacío al que se vuelve si se cancela
        Mode origin = Mode::Rack; ///< modo de origen del panel (la sincronización lo pierde mientras no hay vista)
    };
    PanelReturn panelReturn_;
    void onFloatingChanged();
    /// WS-114 (b): a qué modo de origen hay que volver al cerrar la capa del plugin o de la biblioteca.
    void returnToOrigin(Mode origin);
    static PanelOrigin panelOriginFor(Mode mode) noexcept;

    /// WS-092: tras añadir un plugin desde el usuario local se entra en su pantalla (con el editor propio). El id llega
    /// con la respuesta del motor, así que se espera al primer plugin nuevo del canal.
    struct PendingAddOpen
    {
        bool active = false;
        ChannelId channel;
        std::vector<std::uint32_t> before; ///< ids de los slots del canal antes de añadir
        juce::uint32 untilMs = 0;
    };
    PendingAddOpen pendingAdd_;
    ChannelId pickChannel_;                 ///< WS-092: canal de la biblioteca abierta para añadir
    std::vector<std::uint32_t> pickBefore_; ///< WS-092: sus slots al abrir la biblioteca
    bool pickAdds_ = false;                 ///< WS-092: la biblioteca está en modo añadir (no sustituir)
    bool librarySide_ = false; ///< WS-229 (a): la biblioteca está abierta como lateral DENTRO de la pantalla de plugin

    // ---- WS-083: flujo de copiar cadena / aplicar plantilla (un solo flujo a la vez)
    enum class FlowKind : std::uint8_t
    {
        None,
        CopyChain,
        ApplyTemplate
    };
    enum class FlowStep : std::uint8_t
    {
        Idle,
        PickTarget,   ///< panel: a qué canal copiar
        PickTemplate, ///< panel: qué plantilla aplicar
        PickMissing,  ///< panel: la plantilla pide plugins que no están instalados
        PickMode,     ///< panel: «Añadir al final» / «Reemplazar» (o confirmar el presupuesto)
        Removing,     ///< Reemplazar: esperando a que el motor quite los plugins del destino
        Copying,      ///< ChainCopyJob en marcha
        Importing,    ///< esperando la respuesta de `chain.importRfx`
        Dropping      ///< quitando los plugins ausentes que trajo la plantilla
    };
    struct TemplateFlow
    {
        FlowKind kind = FlowKind::None;
        FlowStep step = FlowStep::Idle;
        ChannelId source;      ///< CopyChain: canal de origen
        ChannelId destination; ///< canal que recibe
        std::string templateName;
        TransferMode mode = TransferMode::Append;
        bool missingDecided = false;
        bool dropMissing = false;
        std::vector<PluginId> sourceIds; ///< CopyChain: plugins de origen en orden
        std::vector<PluginId> before;    ///< todos los plugins del rack antes de empezar (deshacer)
        std::unique_ptr<ChainCopyJob> job;
        std::uint64_t expectSeq = 0;
        std::int64_t startedMs = 0;
        int destinationBefore = 0;    ///< plugins del destino antes de añadir (0 si se reemplazó)
        bool removedExisting = false; ///< Reemplazar quitó plugins del destino
        int importedCount = 0;
        std::string sourceLabel; ///< «1 · Voz» o el nombre de la plantilla
    };
    struct PendingSave
    {
        bool active = false;
        ChannelId channel;
        TemplateInfo info;
        std::uint64_t expectSeq = 0;
    };
    TemplateFlow flow_;
    PendingSave save_;
    std::uint64_t lastTransferSeq_ = 0;
    bool pumpingFlow_ = false;
    std::function<std::int64_t()> flowClock_; ///< WS-320: reloj inyectable de los plazos del flujo
    std::int64_t flowNowMs() const;
    std::unique_ptr<TemplateStore> templates_;
    std::unique_ptr<TextEntryPanel> entry_;
    std::vector<ChoiceEntry> rootChannelMenuEntries(const RemovePlan& plan) const;
    bool isTemplateMenuId(const std::string& id) const;
    bool chooseTemplateEntry(const std::string& id);
    void ensureChoicePanel();
    /// Medida de texto con la tipografía del panel de opciones (para recortar por palabra, WS-102).
    TextMeasure panelMeasure(bool bold) const;
    /// WS-102: con `fit`, el panel se coloca primero para conocer su ancho y `fit` recorta por palabra el título y las
    /// filas
    /// (`fitWords` y compañía) con ese ancho antes del contenido definitivo.
    using FlowFit =
        std::function<void(float titleWidth, float rowWidth, std::string& title, std::vector<ChoiceEntry>& entries)>;
    void showFlowPanel(const juce::String& title, std::vector<ChoiceEntry> entries, const juce::String& message = {},
                       const FlowFit& fit = {});
    void showCopyTargets();
    void showTemplatePicker();
    void continueTransfer();
    void showModePanel(const TransferPlan& append, const TransferPlan& replace, const juce::String& message);
    bool chooseTemplateByName(const std::string& name);
    TransferSource flowSource() const;
    void executeFlow();
    void startFlowWork();
    void pumpFlow();
    void finishCopy();
    void abortFlow(const juce::String& text, bool error = true);
    void onChainTransfer();
    void handleSaveResult(const ChainTransferResult& result);
    void handleImportResult(const ChainTransferResult& result);
    void cancelTemplatePick();
    void wirePluginsForTemplates();
    juce::String submitSaveTemplate(ChannelId channel, const juce::String& name, const juce::String& description);
    /// WS-308: acciones de PRUEBA y de captura de las plantillas (`tplname`, `tpldesc`, `tplsave`, `tplcancel`,
    /// `tplopen`, `tplapply`, `copychain`); `std::nullopt` si la acción no es suya. Su respuesta («ok», «sin panel»,
    /// «rechazado: …») es un código de diagnóstico para los tests, no un texto de la interfaz: no se traduce (ADR-0019
    /// §11) y ninguna pantalla la muestra.
    std::optional<std::string> runTemplateAction(const juce::StringArray& parts);
    void checkOpenOnAdd();
    std::vector<std::uint32_t> slotIdsOf(ChannelId channel) const;

    // WS-044 (b), ahora con ModeNav (WS-114 b): la biblioteca y la pantalla del plugin abiertas desde la vista Cadena
    // vuelven a ella al cerrarse, porque `nav_.mode` es el modo de origen de la capa.

    juce::uint32 startMs_ = 0;
    double tickClock_ = 0.0; ///< reloj de `plugins:tick` (escaneo simulado sin temporizador)
    bool panning_ = false;
    juce::Point<int> lastPan_;
};
} // namespace backlinedsp::ui
