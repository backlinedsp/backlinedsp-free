#pragma once

// Extensión propia del plugin de prueba ws-test.clap (WS-014 a; GUI en b): los tests la piden con
// plugin->get_extension(plugin, kWsTestClapControlId) para simular lo que haría el editor o la lógica interna del
// plugin desde main u otro hilo y para leer contadores. Sólo headers de clap (la comparten el plugin y los tests).
//
// Descriptores del binario:
//   ws.test.clap            "WS TestClap"           main estéreo in-place, configurable a mono
//   ws.test.clap.sidechain  "WS TestClap Sidechain" + puerto "Sidechain" estéreo (configurable a mono), declara gui
//   ws.test.clap.stereo     "WS TestClap Stereo"    main estéreo sin in-place, no configurable, latencia inicial 32
//
// Parámetros (clap_id: nombre, rango plano, flags):
//   1001 Gain     -60..+12 dB, texto "x.x dB"            automatizable
//   1002 Mode     0..2 Clean/Warm/Hot                    stepped + enum
//   1003 Enabled  0..1 Off/On (por defecto 1)            stepped
//   1004 Bypass   0..1                                   stepped + bypass
//   1005 Level    0..1 pico de salida del último bloque  read-only (lo escribe process)
//   1006 Latency  0..16384 muestras                      stepped; cambiarlo activo pide request_restart
//   1007 Tail     0..30 s                                cambiarlo en process llama a tail.changed desde el audio
//   1008 Probe    0..3 thread-check visto en process     read-only; 1 = main, 2 = audio
//   2001 Freq     20..20000 Hz, módulo "Band 1"
//   3001 Unused   0..1                                   hidden
// Audio: salida = entrada retrasada `Latency` muestras x ganancia (x1 con Bypass o sin Enabled). Con sidechain anota
// el pico y los canales del puerto de key.
//
// GUI (WS-014 b; sólo ws.test.clap.sidechain y sólo en Win32): ventana hija que pinta un color y su tamaño, 400x300
// píxeles físicos al crearla, redimensionable entre kWsGuiMin* y kWsGuiMax* (adjust_size redondea a múltiplos de 10).
// En modo flotante crea una ventana propia sin activarse (WS_EX_NOACTIVATE) que pertenece a la del host
// (set_transient). Cada llamada gui.* queda en un registro (kGuiCall*) para comprobar el orden.

#include <clap/clap.h>

#include <cstdint>

inline constexpr char kWsTestClapControlId[] = "ws.test-clap.control";
inline constexpr char kWsTestClapId[] = "ws.test.clap";
inline constexpr char kWsTestClapSidechainId[] = "ws.test.clap.sidechain";
inline constexpr char kWsTestClapStereoId[] = "ws.test.clap.stereo";

enum WsTestClapParam : clap_id
{
    kWsGain = 1001,
    kWsMode = 1002,
    kWsEnabled = 1003,
    kWsBypass = 1004,
    kWsLevel = 1005,
    kWsLatency = 1006,
    kWsTail = 1007,
    kWsProbe = 1008,
    kWsFreq = 2001,
    kWsUnused = 3001
};

/// Contadores que expone query(). Los "Wrong" cuentan llamadas que el plugin recibió en un hilo que el thread-check
/// del host no reconoce como el que exige CLAP.
enum WsTestClapQuery : int
{
    kQueryActivateCalls = 0,
    kQueryDeactivateCalls,
    kQueryStartCalls,
    kQueryStopCalls,
    kQueryProcessCalls,
    kQueryFlushCalls,
    kQueryOnMainThreadCalls,
    kQueryMaxFrames,
    kQueryKeyPeak,
    kQueryKeyChannels,
    kQueryMainChannels,
    kQueryRejectedStates,
    kQueryLiveInstances,
    kQueryEntryInits,
    kQueryWrongThreadCalls,
    kQueryActiveLatency,
    kQueryLastMinFrames,
    kQueryLastMaxFrames,
    kQueryHostGestureEvents,
    // GUI (WS-014 b)
    kQueryGuiCreated,  ///< 1 entre create y destroy
    kQueryGuiFloating, ///< 1 si se creó flotante
    kQueryGuiWidth,    ///< tamaño actual, píxeles de la API
    kQueryGuiHeight,
    kQueryGuiScale, ///< último set_scale (1 si no hubo)
    kQueryGuiCreateCalls,
    kQueryGuiDestroyCalls,
    kQueryGuiShowCalls,
    kQueryGuiHideCalls,
    kQueryGuiSetSizeCalls,
    kQueryGuiWindowVisible, ///< IsWindowVisible de la ventana del plugin
    kQueryGuiPaints,        ///< WM_PAINT atendidos
    kQueryGuiLogCount,
    kQueryGuiLiveWindows,    ///< ventanas del plugin vivas en el proceso (todas las instancias)
    kQueryGuiLeakedAtDestroy ///< plugins destruidos con la GUI aún creada (el host no llamó a destroy; todas)
};

/// Modos de la GUI (gui_configure).
enum WsTestClapGuiMode : int
{
    kGuiModeEmbedded = 0,     ///< sólo incrustada (por defecto)
    kGuiModeFloatingOnly = 1, ///< sólo flotante
    kGuiModeNone = 2,         ///< ninguna API admitida
    kGuiModeBoth = 3          ///< incrustada y flotante; get_preferred_api prefiere flotante
};

/// Registro de llamadas gui.* (gui_log).
enum WsTestClapGuiCall : int
{
    kGuiCallGetPreferredApi = 1,
    kGuiCallCreate,
    kGuiCallDestroy,
    kGuiCallSetScale,
    kGuiCallGetSize,
    kGuiCallCanResize,
    kGuiCallGetResizeHints,
    kGuiCallAdjustSize,
    kGuiCallSetSize,
    kGuiCallSetParent,
    kGuiCallSetTransient,
    kGuiCallSuggestTitle,
    kGuiCallShow,
    kGuiCallHide
};

inline constexpr uint32_t kWsGuiDefaultWidth = 400;
inline constexpr uint32_t kWsGuiDefaultHeight = 300;
inline constexpr uint32_t kWsGuiMinWidth = 200;
inline constexpr uint32_t kWsGuiMinHeight = 150;
inline constexpr uint32_t kWsGuiMaxWidth = 2000;
inline constexpr uint32_t kWsGuiMaxHeight = 1500;

struct ws_test_clap_control
{
    /// Como el editor: gesto + valor + fin de gesto en la siguiente salida de eventos; pide request_flush desde el hilo
    /// que llama.
    void(CLAP_ABI* edit)(const clap_plugin_t* plugin, clap_id param, double plain);
    void(CLAP_ABI* begin_gesture)(const clap_plugin_t* plugin, clap_id param);
    void(CLAP_ABI* end_gesture)(const clap_plugin_t* plugin, clap_id param);
    /// Cambia la latencia desde main: activo, pide request_restart; desactivado, se aplica en el próximo activate.
    void(CLAP_ABI* request_latency)(const clap_plugin_t* plugin, uint32_t samples);
    /// host log desde el hilo que llama.
    void(CLAP_ABI* log)(const clap_plugin_t* plugin, int32_t severity, const char* text);
    /// En el próximo process(): host log desde el audio con este texto (literal estático).
    void(CLAP_ABI* log_on_next_process)(const clap_plugin_t* plugin, int32_t severity);
    /// Renombra el parámetro y llama a params.rescan(INFO) (main).
    void(CLAP_ABI* rename)(const clap_plugin_t* plugin, clap_id param, const char* name);
    /// Cambia el valor sin evento y llama a params.rescan(VALUES) (main), como al cargar un preset propio.
    void(CLAP_ABI* set_silently)(const clap_plugin_t* plugin, clap_id param, double plain);
    /// host request_callback desde el hilo que llama.
    void(CLAP_ABI* request_callback)(const clap_plugin_t* plugin);
    /// host state.mark_dirty (main).
    void(CLAP_ABI* mark_dirty)(const clap_plugin_t* plugin);
    /// thread-check del host desde el hilo que llama: bit 0 = is_main_thread, bit 1 = is_audio_thread.
    int(CLAP_ABI* thread_check)(const clap_plugin_t* plugin);
    /// Valor plano actual de un parámetro tal como lo ve el procesador.
    double(CLAP_ABI* plain)(const clap_plugin_t* plugin, clap_id param);
    double(CLAP_ABI* query)(const clap_plugin_t* plugin, int what);
    /// Con `enabled`, el plugin llama a request_restart dentro de cada activate (plugins que lo piden siempre).
    void(CLAP_ABI* restart_on_activate)(const clap_plugin_t* plugin, bool enabled);

    // --- GUI (WS-014 b) ---------------------------------------------------------------------------------------------
    /// Modo (kGuiMode*) y si can_resize devuelve true. Se aplica a la próxima negociación y al próximo create.
    void(CLAP_ABI* gui_configure)(const clap_plugin_t* plugin, int mode, bool resizable);
    /// clap_host_gui desde el hilo que llama; devuelven lo que contesta el host. Si request_resize se acepta, el plugin
    /// redimensiona su ventana (desde otro hilo, de forma asíncrona).
    bool(CLAP_ABI* gui_request_resize)(const clap_plugin_t* plugin, uint32_t width, uint32_t height);
    bool(CLAP_ABI* gui_request_show)(const clap_plugin_t* plugin);
    bool(CLAP_ABI* gui_request_hide)(const clap_plugin_t* plugin);
    /// Como si el usuario cerrara la ventana flotante (o se perdiera la GUI): con `destroyed`, el plugin destruye su
    /// ventana antes de avisar.
    void(CLAP_ABI* gui_closed)(const clap_plugin_t* plugin, bool destroyed);
    /// Ventana del plugin (HWND) y la que le dio el host (set_parent o set_transient); nullptr si no hay.
    void*(CLAP_ABI* gui_window)(const clap_plugin_t* plugin);
    void*(CLAP_ABI* gui_parent)(const clap_plugin_t* plugin);
    /// Entrada `index` del registro de llamadas gui.* (kGuiCall*); -1 fuera de rango.
    int(CLAP_ABI* gui_log)(const clap_plugin_t* plugin, int index);
    void(CLAP_ABI* gui_clear_log)(const clap_plugin_t* plugin);
};
