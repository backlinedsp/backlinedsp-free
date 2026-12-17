#pragma once

// WS-154: ayuda de cada control. `HelpTexts.cpp` lleva la lista de ids y los textos viven en el catálogo de idiomas
// (`i18n/help/<idioma>.json`, clave `help.<id>`; WS-346) para revisarlos y traducirlos en un solo sitio. Un control se
// marca con `help::set(componente, "rack.mute")`; la burbuja de ayuda
// (`HelpLayer`) busca el texto en ese componente o, si no lo tiene, en el ascendiente más cercano que sí lo tenga.
// Las frases son cortas, de técnico de sonido, y describen lo que el control hace de verdad (y cuándo el modo SHOW lo
// bloquea). Nada aquí toca el hilo de audio ni el modelo: es sólo texto sobre componentes.

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>
#include <string_view>
#include <vector>

namespace backlinedsp::ui::help
{
struct Entry
{
    std::string_view id;
    std::string_view
        text; ///< UTF-8. En las de core, en el idioma actual: vale hasta la siguiente consulta tras cambiar de idioma
};

/// Toda la tabla de core (para el test de textos y para revisarlos). No incluye las entradas contribuidas por las
/// extensiones de la interfaz (`registerEntries`, WS-190 b): ésas están en `registeredEntries()`.
[[nodiscard]] const std::vector<Entry>& entries();
/// La entrada de `id` (de core o contribuida), o nullptr si no existe.
[[nodiscard]] const Entry* find(std::string_view id);

/// WS-190 (b), enchufe de la interfaz (ADR-0015): una extensión añade sus textos de ayuda. Hilo de mensajes; se llama
/// antes de crear las vistas que los usan. Todo o nada: si algún id ya existe (en core o en otra contribución) o se
/// repite dentro del lote, NO se añade ninguna entrada, se anota en el log de JUCE y se devuelve false (no hay
/// `jassert`: el rechazo es un camino normal y se prueba). Los textos deben ser literales (`Entry` guarda
/// `string_view`).
bool registerEntries(const std::vector<Entry>& entries);
/// Retira las entradas contribuidas con esos ids (las de core nunca se tocan). Los ids que no están se ignoran.
void unregisterEntries(const std::vector<Entry>& entries);
/// Las entradas contribuidas hoy, en orden alfabético de id.
[[nodiscard]] std::vector<Entry> registeredEntries();

/// WS-194: ayuda que depende de lo que hay bajo el puntero (el lienzo de la Cadena explica el nodo o el cable
/// señalado).
struct PointHelp
{
    juce::String text;
    juce::Rectangle<int> anchor; ///< lo señalado, en coordenadas del propietario; la burbuja se aparta de ello
    juce::Rectangle<int> avoid;  ///< zona del propietario que la burbuja tampoco debe tapar (vacía = ninguna)
};

/// Un componente con ayuda que implementa esto la pide por punto: `helpAt` recibe el punto en sus coordenadas y
/// devuelve el texto de lo que hay ahí, o nullopt para dar el texto general de su `id` (el fondo).
class PointHelpProvider
{
public:
    virtual ~PointHelpProvider() = default;
    [[nodiscard]] virtual std::optional<PointHelp> helpAt(juce::Point<int> local) const = 0;
};

/// Marca `c` con el texto de ayuda `id`. Sin efecto visible ni de foco.
void set(juce::Component& c, std::string_view id);
/// WS-269: quita la marca de ayuda de `c` (vuelve a valer la de su ascendiente). Sin efecto si no tenía.
void clear(juce::Component& c);
/// El `id` con el que se marcó `c` (vacío si no tiene).
[[nodiscard]] juce::String idOf(const juce::Component& c);
/// `c` o su ascendiente más cercano que tenga ayuda; nullptr si ninguno.
[[nodiscard]] juce::Component* ownerOf(juce::Component* c);
/// Texto de la ayuda de `c` (ver `ownerOf`); vacío si no hay.
[[nodiscard]] juce::String textFor(const juce::Component* c);
} // namespace backlinedsp::ui::help
