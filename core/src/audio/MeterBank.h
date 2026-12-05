#pragma once

// Medidores pico/RMS de los canales físicos (WS-010). Implementa MeterSource: dos atómicos por medidor reservados al
// abrir el dispositivo; el audio hace fetch-max del pico en cada bloque y publica el RMS (ventana de ~300 ms) cada
// sampleRate / kMeterRateHz muestras; main lee y pone los picos a cero. No es API pública.

#include "backlinedsp/audio/AudioBlock.h"
#include "backlinedsp/audio/Meters.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace backlinedsp::audio_detail
{
/// Tramos de la ventana RMS: 9 tramos de 1/kMeterRateHz s = 300 ms (Meters.h: "rms = ventana de ~300 ms").
inline constexpr int kRmsWindowSlots = 9;

/// Banco de medidores físicos. @thread prepare/meterCount/readMeters: main; process: audio
/// @owner AudioCallbackCore (dentro de AudioEngine) @blocking rt en process(), no en el resto
class MeterBank final : public MeterSource
{
public:
    /// Reserva un medidor por canal físico activo (índices desde 0, como DeviceBlock) y pone todo a cero. Claves:
    /// PhysicalInput/PhysicalOutput con owner = canal físico desde 1 y lane 0.
    /// @thread main, con el callback parado @owner reserva la memoria @blocking no (asigna)
    void prepare(std::span<const int> activeInputs, std::span<const int> activeOutputs, double sampleRate);

    /// Mide un bloque. Canales nullptr: no suman pico y cuentan como silencio en el RMS.
    /// @thread audio @owner `block` prestado durante la llamada @blocking rt
    void process(const DeviceBlock& block) noexcept;

    std::size_t meterCount() const override;
    std::size_t readMeters(std::span<MeterReading> out) override;

    /// Publicaciones de RMS desde prepare(): una cada samplesPerPublication() muestras de audio.
    /// @thread any @owner valor @blocking rt
    [[nodiscard]] std::uint64_t publications() const noexcept;

    /// Muestras entre publicaciones: round(sampleRate / kMeterRateHz). @thread any @owner valor @blocking rt
    [[nodiscard]] int samplesPerPublication() const noexcept;

private:
    struct Meter
    {
        MeterKey key;
        bool isInput = true;
        int channel = 0; ///< índice físico desde 0
        std::atomic<float> peak{0.0f};
        std::atomic<float> rms{0.0f};
        // Estado privado del hilo de audio.
        double chunkSumSquares = 0.0;
        std::array<double, kRmsWindowSlots> slotSumSquares{};
    };

    static_assert(std::atomic<float>::is_always_lock_free, "los medidores necesitan atómicos float sin lock");

    void publish() noexcept;

    std::unique_ptr<Meter[]> meters_;
    std::size_t count_ = 0;
    int samplesPerPublication_ = 1;
    // Estado privado del hilo de audio.
    int chunkFill_ = 0;
    int slotPos_ = 0;
    int slotsFilled_ = 0;
    std::atomic<std::uint64_t> publications_{0};
};
} // namespace backlinedsp::audio_detail
