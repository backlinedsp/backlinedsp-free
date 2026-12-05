#pragma once

// Buzón de un solo hueco para los errores que el driver avisa desde sus hilos
// (AudioIODeviceCallback::audioDeviceError). Sin mutex: un estado atómico decide quién escribe y quién lee; si ya hay
// un mensaje sin leer, el nuevo se cuenta y se descarta (main sólo necesita saber que hubo error y un texto
// representativo). No es API pública.

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace backlinedsp::audio_detail
{
/// @thread post: cualquier hilo del driver; take: main @owner copia el texto en un buffer propio @blocking ver métodos
class ErrorMailbox
{
public:
    static constexpr std::size_t kMaxTextBytes = 255;

    /// Deja `utf8` (truncado a kMaxTextBytes) si el buzón está vacío; si no, lo descarta y lo cuenta.
    /// @thread any @owner copia el texto @blocking rt (no asigna ni espera)
    void post(const char* utf8) noexcept
    {
        posted_.fetch_add(1, std::memory_order_relaxed);
        int expected = kEmpty;
        if (!state_.compare_exchange_strong(expected, kWriting, std::memory_order_acquire, std::memory_order_relaxed))
        {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        std::size_t n = 0;
        if (utf8 != nullptr)
            for (; n < kMaxTextBytes && utf8[n] != '\0'; ++n)
                text_[n] = utf8[n];
        text_[n] = '\0';
        state_.store(kReady, std::memory_order_release);
    }

    /// Recoge el mensaje pendiente y vacía el buzón. @thread main @owner devuelve una copia @blocking no (asigna)
    std::optional<std::string> take()
    {
        int expected = kReady;
        if (!state_.compare_exchange_strong(expected, kReading, std::memory_order_acquire, std::memory_order_relaxed))
            return std::nullopt;
        std::string message(text_.data());
        state_.store(kEmpty, std::memory_order_release);
        return message;
    }

    /// Avisos recibidos (incluidos los descartados). @thread any @blocking rt
    [[nodiscard]] std::uint64_t posted() const noexcept
    {
        return posted_.load(std::memory_order_relaxed);
    }

    /// Avisos descartados porque el buzón estaba ocupado. @thread any @blocking rt
    [[nodiscard]] std::uint64_t dropped() const noexcept
    {
        return dropped_.load(std::memory_order_relaxed);
    }

private:
    static constexpr int kEmpty = 0, kWriting = 1, kReady = 2, kReading = 3;
    std::atomic<int> state_{kEmpty};
    std::array<char, kMaxTextBytes + 1> text_{};
    std::atomic<std::uint64_t> posted_{0};
    std::atomic<std::uint64_t> dropped_{0};
};
} // namespace backlinedsp::audio_detail
