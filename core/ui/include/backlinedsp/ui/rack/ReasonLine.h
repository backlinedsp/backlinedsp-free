#pragma once

// WS-253 (a): la línea de motivo. Una sola línea de texto en la franja de modos (donde hoy pone la latencia), sin caja,
// que dice por qué algo «no se puede» («Bloqueado en modo SHOW») o da una pista de gesto («Toca SHOW otra vez…») y se
// borra sola a los pocos segundos. Nada que cerrar a mano, nada que tape. Un mismo motivo repetido no se apila ni
// parpadea: sólo renueva su caducidad. Lógica pura y sin JUCE: el tiempo lo pone quien llama.
// @thread main

#include <cstdint>
#include <string>

namespace backlinedsp::ui
{
enum class ReasonKind : std::uint8_t
{
    Error,   ///< «no se pudo»: el rechazo de una orden o un bloqueo
    Warning, ///< aviso de lo que se acaba de intentar (p. ej. «Sin enlace con el motor»)
    Hint     ///< pista de gesto («Mantén 1 s para desactivarlo»)
};

enum class ReasonPost : std::uint8_t
{
    Appeared, ///< el texto sale ahora (nuevo, o el anterior ya se había borrado)
    Renewed   ///< ya estaba a la vista con ese mismo texto: sólo se alarga su caducidad
};

class ReasonLine
{
public:
    /// Cuánto dura el texto a la vista.
    static constexpr int kShowMs = 5000;
    /// Cuánto dura el realce del control tocado.
    static constexpr int kFlashMs = 450;

    /// Publica un motivo. Un texto vacío no hace nada.
    ReasonPost post(const std::string& text, ReasonKind kind, std::int64_t nowMs);
    /// Borra el texto si caducó. true si cambió lo que se ve.
    bool tick(std::int64_t nowMs);
    void clear() noexcept;

    [[nodiscard]] bool active() const noexcept
    {
        return !text_.empty();
    }
    [[nodiscard]] const std::string& text() const noexcept
    {
        return text_;
    }
    [[nodiscard]] ReasonKind kind() const noexcept
    {
        return kind_;
    }
    /// Cuántas veces ha SALIDO un motivo (no cuenta las renovaciones del mismo texto): lo que las pruebas llaman «un
    /// solo aviso por toque».
    [[nodiscard]] int appearances() const noexcept
    {
        return appearances_;
    }
    /// ¿Sigue el realce del control tocado? (Se enciende en cada `post`, también al renovar.)
    [[nodiscard]] bool flashing(std::int64_t nowMs) const noexcept
    {
        return flashUntilMs_ != 0 && nowMs < flashUntilMs_;
    }

private:
    std::string text_;
    ReasonKind kind_ = ReasonKind::Error;
    std::int64_t untilMs_ = 0;
    std::int64_t flashUntilMs_ = 0;
    int appearances_ = 0;
};
} // namespace backlinedsp::ui
