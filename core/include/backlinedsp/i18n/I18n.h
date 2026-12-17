#pragma once
// ADR-0019: textos de la interfaz por clave estable. C++20 puro (sin JUCE); nlohmann sólo en el .cpp.
// Hilo: el de mensajes de la UI (o el del test). El motor y el hilo de audio no la usan nunca.
// REGLA (WS-313, ADR-0019 §2): toda la API de este archivo (`tr`, `trJson`, `has`, `list`, `numberStyle`, `language`,
// `available`, `resolveInitial`, `setLanguage`, `setUserDirectory`, `addSource`, `setWarningHandler`) comparte un
// estado global sin cerrojos (caché de catálogos, claves ya avisadas, idioma actual) y sólo se llama desde UN hilo, el
// «dueño»: el primer hilo que usa la API (en la app, el de mensajes, que fija el idioma en `AppRoot::start` antes de
// arrancar ningún hilo). `setLanguage` sólo lo reclama si no hay dueño; en los tests lo reclama siempre
// `resetForTests`. La regla alcanza a lo que llega a la biblioteca directa o indirectamente (p. ej. los formateadores
// de `DesignText.h` leen `numberStyle`). Un hilo de trabajo no compone texto: entrega datos (ids, códigos, números) y
// la interfaz los traduce al recibirlos o al pintarlos (como `DeviceScanner`, WS-312; la proyección del rack, WS-317).
// Se vigila: una llamada desde otro hilo dispara un `assert` en Debug y un aviso (una sola vez por proceso) en Release;
// sin cerrojo. En los ejecutables de tests, el listener compartido termina con error el caso que la provoque.
#include <concepts>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace backlinedsp::i18n
{
/// Valor de un marcador {name}. Los números enteros se escriben con el estilo del idioma y deciden el plural si el
/// marcador se llama "count"; los textos (ya formateados: «2,7 ms», «5 Batería») van tal cual.
using Value = std::variant<std::string_view, std::int64_t, double>;
namespace detail
{
template <typename T>
concept NotANumber = std::same_as<T, bool> || std::same_as<T, char> || std::same_as<T, wchar_t> ||
                     std::same_as<T, char8_t> || std::same_as<T, char16_t> || std::same_as<T, char32_t>;
} // namespace detail

struct Arg
{
    std::string_view name;
    Value value;

    Arg(std::string_view n, Value v) : name(n), value(std::move(v))
    {
    }
    /// Cualquier entero (`int`, `long`, `std::size_t`…) se guarda como `std::int64_t`; sin esto `{"n", 3}` es ambiguo
    /// entre `int64_t` y `double`. `bool` y los tipos de carácter (`char`, `wchar_t`, `char8_t`…) no se aceptan.
    template <std::integral T>
        requires(!detail::NotANumber<T>)
    Arg(std::string_view n, T v) : name(n), value(static_cast<std::int64_t>(v))
    {
    }
    template <std::integral T>
        requires(detail::NotANumber<T>)
    Arg(std::string_view, T) = delete;
};

/// Catálogos que trae un módulo: "core" (app., help., remote., engine.) o "pro" (pro.). Sólo define claves de su
/// prefijo.
struct CatalogSource
{
    std::string domain;
    std::vector<std::string> prefixes;                                                    ///< {"acme."}
    std::function<std::vector<std::string_view>(std::string_view language)> embeddedJson; ///< vacío si no lo trae
};

struct Language
{
    std::string code;       ///< BCP 47: "es", "en", "pt-BR"; "qps-ploc" = pseudo-idioma de pruebas
    std::string nativeName; ///< "Español", "Português (Brasil)"
    double coverage = 0.0;  ///< claves con texto propio / claves del español (0..1)
    bool official = false;  ///< revisado por un hablante nativo (languages.json)
};

struct NumberStyle
{
    std::string_view decimal = ",";
    bool spaceBeforePercent = true;
};

void addSource(CatalogSource source);             ///< al arrancar; core se añade sola. Prefijo ajeno = error
void setUserDirectory(std::filesystem::path dir); ///< <datos>/i18n: pisa claves y añade idiomas de traductor
bool setLanguage(std::string_view code);          ///< false si no hay catálogo (se queda el anterior)
/// "es" mientras nadie llame a setLanguage. La vista apunta al estado interno: caduca en la siguiente llamada a
/// `setLanguage`, `setUserDirectory`, `addSource` o `resetForTests`; quien la guarde, que la copie a un `std::string`.
[[nodiscard]] std::string_view language() noexcept;
[[nodiscard]] std::vector<Language> available();
/// --lang > preferencia > idiomas del sistema (exacto, luego mismo idioma base) > "en". Pura.
[[nodiscard]] std::string resolveInitial(std::optional<std::string_view> commandLine,
                                         std::optional<std::string_view> preference,
                                         std::span<const std::string> systemLanguages);
/// Texto de `key` en el idioma actual con la cadena de reserva de ADR-0019 §6. Nunca lanza.
/// SÓLO desde el hilo dueño (ver la regla al principio del archivo); vale para toda la API de la biblioteca.
[[nodiscard]] std::string tr(std::string_view key, std::initializer_list<Arg> args = {});
[[nodiscard]] bool has(std::string_view key);
/// ADR-0019 §9, enmienda WS-334. Compone `key` (o `key.<form>` si `argsJson` trae "form") con los argumentos de un
/// objeto JSON: textos y enteros tal cual (un entero llamado `count` elige el plural); un objeto {"code", "args"} se
/// compone antes con `causePrefix` + code y entra como texto, hasta DOS niveles (texto -> causa -> causa; un tercero da
/// nullopt; enmienda de la fase 4). Un objeto número {"number": x, "decimals": n[, "sign": "always"]} (n de 0 a 3, no
/// es una causa y vale en cualquier nivel) se escribe con n decimales fijos, el separador del idioma y el menos U+2212;
/// un objeto sin `code` ni `number`, o con `number`/`decimals`/`sign` mal formados, da nullopt. `decimals` puede venir
/// como `2.0` (vale 2: JSON.parse no distingue); un objeto con `code` y `number` a la vez es un número; las claves que
/// sobran se ignoran; `count` no puede ser un objeto. nullopt si el JSON no
/// es un objeto, si ningún catálogo de la cadena de reserva tiene la clave o si un marcador no tiene argumento. Nunca
/// lanza. Hilo: el dueño de la biblioteca (el de mensajes de la interfaz; §2).
[[nodiscard]] std::optional<std::string> trJson(std::string_view key, std::string_view argsJson,
                                                std::string_view causePrefix = "engine.cause.");
[[nodiscard]] NumberStyle numberStyle() noexcept;
[[nodiscard]] std::string list(std::span<const std::string> items); ///< «A, B y C» / «A, B and C»
void resetForTests();                                               ///< vuelve a "es" sin carpeta de usuario

/// Añadido de WS-259 (no está en el anexo B.1 del ADR): destino de los avisos de la biblioteca (clave sin traducir, un
/// aviso por clave; catálogo dañado; fuente rechazada). Sin destino, los avisos van a la salida de error.
/// `resetForTests` lo quita. El destino se llama en el hilo que provoca el aviso y no debe llamar a la biblioteca.
void setWarningHandler(std::function<void(std::string_view message)> handler);
} // namespace backlinedsp::i18n
