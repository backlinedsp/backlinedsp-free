#pragma once

// WS-344: lógica pura (sin JUCE) del apartado «Idioma» de Ajustes. Qué idiomas se ofrecen (cada uno en su propia
// lengua), la elección pendiente de confirmar y el texto bilingüe de la confirmación. Probada sin ventanas.
//
// El cambio de idioma de la aplicación de escritorio se aplica al reiniciar la interfaz (ADR-0019 §14, D5): elegir otro
// idioma sólo deja una confirmación pendiente; no cambia nada hasta que el usuario confirma.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp::ui
{
/// Un idioma del selector. `name` es su nombre en su propia lengua («Español», «English»): se encuentra aunque no se
/// entienda la interfaz. Los nombres no se traducen. @thread main @owner valor @blocking no
struct LanguageOption
{
    std::string code; ///< BCP 47: «es», «en»
    std::string name; ///< «Español», «English»
    bool active = false;
    friend bool operator==(const LanguageOption&, const LanguageOption&) = default;
};

/// Los idiomas publicados (languages.json y carpeta de usuario), sin el pseudo-idioma de pruebas, con el español
/// primero, luego el inglés y el resto por código. `activeCode` marca el que está en uso (el efectivo, aunque venga de
/// `--lang=`). SÓLO desde el hilo dueño de la biblioteca de textos (ADR-0019 §2). @thread main @owner valor @blocking
/// no
[[nodiscard]] std::vector<LanguageOption> languageOptions(std::string_view activeCode);

/// Lo que se ve en la confirmación: dos idiomas a la vez (es / en) para que quien eligió por error un idioma que no lee
/// pueda volver. No depende del idioma activo. @thread main @owner valor @blocking no
struct LanguageConfirmView
{
    std::string
        text; ///< «Para cambiar a English, BacklineDSP se reinicia. / BacklineDSP restarts to switch to English.»
    std::string confirmLabel; ///< «Confirmar / Confirm»
    std::string cancelLabel;  ///< «Cancelar / Cancel»
    friend bool operator==(const LanguageConfirmView&, const LanguageConfirmView&) = default;
};

/// `targetName` = nombre nativo del idioma elegido. @thread main @blocking no
[[nodiscard]] LanguageConfirmView describeLanguageConfirm(std::string_view targetName);

/// La elección pendiente de confirmar del apartado. Puro: no guarda ni reinicia nada; quien lo usa llama a `confirm()`
/// y hace el resto. @thread main @owner la vista @blocking no
class LanguageChoice
{
public:
    /// El usuario tocó `code`. Si es el idioma en uso no hay nada que confirmar (y se descarta lo que hubiera
    /// pendiente); si no, queda pendiente. true = hay una confirmación que enseñar.
    bool choose(std::string_view activeCode, std::string_view code);
    /// «Cancelar»: todo queda como estaba.
    void cancel() noexcept
    {
        pending_.reset();
    }
    /// «Confirmar»: devuelve el idioma elegido y vacía lo pendiente; nullopt si no había nada pendiente.
    [[nodiscard]] std::optional<std::string> confirm();
    [[nodiscard]] const std::optional<std::string>& pending() const noexcept
    {
        return pending_;
    }

private:
    std::optional<std::string> pending_;
};
} // namespace backlinedsp::ui
