#pragma once

// WS-180 (b): lógica pura del módulo de plugin de la dirección A «Consola» (Rack). Tres celdas en una fila (LED +
// «ON»/«BYP» · nombre, formato y latencia con una miniatura de trazo · ojo), con hueco reservado para una cuarta celda
// «S» (solo de plugin, WS-181) que de momento no existe. Sin JUCE: se prueba con Catch2.
//
// - `moduleCellsFor`: reparto horizontal de las celdas por ancho y prioridad (nombre > bypass > ojo > S).
// - `moduleSketchFor`: qué dibujo de trazo lleva un plugin, a partir de la familia que ya clasifica la biblioteca
//   (`pluginFamily`); es un icono del tipo, no una lectura del plugin real.
// - `moduleLookFor`, `moduleEyeLookFor`: de estado a aspecto (LED, texto, rayado, tachado, tinta del ojo).
// - `chooseModuleMeta`: qué línea de meta y qué ancho de miniatura caben en la celda del nombre.

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/PluginFamily.h"
#include "backlinedsp/ui/rack/CardLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace backlinedsp::ui
{
/// WS-181: la celda «S» (solo de plugin) existe en el reparto pero está apagada: no se dibuja ni se puede activar.
/// WS-181 y la enciende cambiando sólo esta constante (y poniendo el dibujo y la orden).
inline constexpr bool kModuleSoloCell = false;

/// Lo que hace falta para repartir una fila de módulo de `width` px.
struct ModuleCellsInput
{
    int width = 0;     ///< ancho del módulo
    int ctl = 44;      ///< ancho de las celdas de bypass, ojo y «S» (objetivo táctil: 44 / 56 px)
    int textMin = 90;  ///< `LayoutMetrics::textMin`
    bool eye = true;   ///< el módulo lleva ojo (false = sin ojo, p. ej. la galería)
    bool solo = false; ///< quiere la celda «S» (con `kModuleSoloCell` apagada nadie la pide)
    int namePad = 8;   ///< relleno horizontal a cada lado del texto del nombre
    /// Un toque en el nombre abre DIRECTAMENTE la pantalla del plugin (el mini-panel no cabe): la columna de identidad
    /// es entonces redundante y opcional, y cede su sitio al ojo. Con `false` (el nombre despliega el mini-panel) la
    /// identidad es obligatoria: es la única zona que abre la pantalla.
    bool nameOpensScreen = false;
};

/// Reparto horizontal: bypass | nombre | identidad | «S»? | ojo?. Cada celda ocupa todo el alto del módulo. La
/// **identidad** (miniatura de trazo o placa de iniciales) existe siempre, también en la forma compacta, mide `ctl` de
/// ancho y toda la altura (objetivo táctil de 44 / 56 px) y un toque en ella abre la pantalla del plugin; el nombre
/// (todo su texto, que termina antes de esa columna) despliega el mini-panel.
struct ModuleCells
{
    int bypassX = 0, bypassW = 0;
    int nameX = 0, nameW = 0;
    int idX = 0, idW = 0;
    bool soloVisible = false;
    int soloX = 0, soloW = 0;
    bool eyeVisible = false;
    int eyeX = 0, eyeW = 0;
};

/// Ancho mínimo de texto que el nombre conserva para admitir una celda más (ojo o «S»): `eyeTextMin(textMin)` (5/8 de
/// `textMin`; el nombre se acorta con «…») más el relleno. El bypass y la identidad nunca se quitan (el primero manda
/// al motor, la segunda es el toque que abre la pantalla); el ojo se queda si tras él el nombre conserva ese mínimo; la
/// «S», si tras ella (y con el ojo) lo conserva también.
///
/// Regla de la identidad (decisión del proyecto, ronda 3): es **obligatoria** sólo cuando el toque en el nombre
/// despliega el mini-panel (`nameOpensScreen == false`); entonces la prioridad es nombre > bypass > identidad > ojo >
/// «S», y si no caben identidad y ojo a la vez gana la identidad (Táctil: el ojo exige 240 px de tarjeta con
/// identidad). Cuando el toque en el nombre abre la pantalla (`true`), la identidad es opcional y la prioridad es
/// nombre > bypass > ojo > identidad > «S»: la identidad sólo aparece si tras el ojo el nombre sigue conservando su
/// mínimo (Táctil: desde 240 px; en 202 px quedan LED + nombre + ojo). No hay botón «⋯»: el menú sigue en la pulsación
/// larga, el clic derecho y Mayús+F10.
[[nodiscard]] ModuleCells moduleCellsFor(const ModuleCellsInput& input) noexcept;

/// Dibujo de trazo de la miniatura del módulo.
enum class ModuleSketch : std::uint8_t
{
    Eq,         ///< curva de EQ con rejilla
    Compressor, ///< curva de transferencia con la diagonal de referencia
    Gate,       ///< pulso con umbral
    DeEsser,    ///< curva con una banda sombreada
    Reverb,     ///< cola: barras que decaen
    Delay,      ///< ecos que decaen
    Plate       ///< familia sin dibujo propio o desconocida: placa neutra con las iniciales
};

/// `Dynamics` se afina por el nombre (de-esser/sibilancia, gate/expander/expansor/puerta, limitador = placa genérica,
/// el resto compresor); `EqFilter`, `Reverb` y `DelayMod` tienen el suyo; Saturación, Tono, Utilidad y Otros llevan la
/// placa con iniciales.
[[nodiscard]] ModuleSketch moduleSketchFor(PluginFamily family, std::string_view name) noexcept;
[[nodiscard]] const char* moduleSketchName(ModuleSketch sketch) noexcept;

/// Color con el que se pinta el LED y el borde de la celda de bypass.
enum class ModuleTone : std::uint8_t
{
    Ok,     ///< verde: activo
    Bypass, ///< ámbar: bypass
    Danger, ///< rojo: fallido, faltante o con salida silenciada
    Neutral ///< gris: cargando o inactivo
};

/// Aspecto del módulo según el estado de la tarjeta. Ninguno depende sólo del color: cada uno lleva su texto.
struct ModuleLook
{
    ModuleTone tone = ModuleTone::Ok;
    bool ledFilled = true; ///< LED lleno (activo) u hueco (bypass, cargando, inactivo)
    std::string label =
        i18n::tr("app.plugin.module.on"); ///< «ON», «BYP», «CARGA», «FALLO», «FALTA», «LÍM.» (UTF-8, del catálogo)
    bool stripes = false;                 ///< rayado ámbar de fondo (bypass)
    bool strike = false;                  ///< nombre tachado (bypass)
    bool dimName = false;                 ///< nombre atenuado (inactivo)
    bool bypassEnabled = true;            ///< la celda de bypass responde al toque
};
[[nodiscard]] ModuleLook moduleLookFor(CardState state, bool missing);

/// Tinta del ojo según su estado.
enum class ModuleEyeInk : std::uint8_t
{
    Normal, ///< abierto a un toque
    Open,   ///< ámbar y ojo relleno: ventana flotante abierta
    Dim,    ///< atenuado y tachado: sin editor o plugin no disponible
    Over,   ///< rojo con marca de aviso: la ventana está a la vista SOBRE PÁNICO/SHOW/cues (WS-179 b)
    Hidden  ///< rojo con marca de aviso y ojo tachado: la ventana se ocultó por tapar PÁNICO (WS-179 b)
};
[[nodiscard]] ModuleEyeInk moduleEyeLookFor(EyeStatus status) noexcept;

/// Elección de la línea de meta y del ancho de miniatura que caben en `avail` px. `candidates` va de la más completa a
/// la más corta; las `keepWithSketch` primeras se mantienen con la miniatura y las demás sólo si la miniatura
/// desaparece. Orden de renuncia: la miniatura se estrecha (ancha, luego estrecha) antes de perder la meta de las
/// candidatas protegidas; sin sitio, se va la miniatura y se prueban todas. Si nada cabe, la última candidata sin
/// miniatura (se corta con «…»).
struct ModuleMetaChoice
{
    std::size_t index = 0; ///< candidata elegida
    int sketchWidth = 0;   ///< 0 = sin miniatura
};
[[nodiscard]] ModuleMetaChoice chooseModuleMeta(std::span<const std::string> candidates, std::size_t keepWithSketch,
                                                int avail, int sketchWide, int sketchNarrow, int gap,
                                                const std::function<int(const std::string&)>& widthOf);
} // namespace backlinedsp::ui
