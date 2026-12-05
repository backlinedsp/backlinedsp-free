#pragma once

// WS-011: fake de PluginInstance para los tests del grafo (ADR-0006 anexo H). Modela un retardo puro de su latencia
// (con una ganancia opcional, para distinguir procesado y seco en el bypass), registra en qué muestra recibe impulsos
// en Main y en Sidechain y cuenta las llamadas a prepare(), release() y process() y los eventos de recall. Usa el
// contrato de sidechain de ProcessSetup/PluginDescription (CA6). process() no asigna.

#include "backlinedsp/params/ParameterModel.h"
#include "backlinedsp/plugins/PluginInstance.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace backlinedsp::test
{
/// Modelo de parámetros vacío. @thread main @owner FakePlugin @blocking no
class NullParameterModel final : public ParameterModel
{
public:
    std::size_t size() const override
    {
        return 0;
    }
    const ParamInfo& info(ParamIndex) const override;
    std::optional<ParamIndex> find(ParamId) const override
    {
        return std::nullopt;
    }
    float value(ParamIndex) const noexcept override
    {
        return 0.0f;
    }
    void setValue(ParamIndex, float, ChangeSource) override
    {
    }
    void gesture(ParamIndex, GesturePhase, ChangeSource) override
    {
    }
    std::string valueToText(ParamIndex, float) const override
    {
        return {};
    }
    std::optional<float> textToValue(ParamIndex, std::string_view) const override
    {
        return std::nullopt;
    }
    std::size_t takeUpdates(std::span<ParamUpdate>) override
    {
        return 0;
    }
    std::uint32_t layoutRevision() const noexcept override
    {
        return 0;
    }
};

/// Llegada de un impulso: muestra absoluta desde el primer process() y su valor.
struct ImpulseHit
{
    std::int64_t sample = -1;
    float value = 0.0f;
};

class FakePlugin final : public PluginInstance
{
public:
    struct Config
    {
        int latency = 0;               ///< latencia reportada y retardo puro que aplica
        int maxLatency = 0;            ///< capacidad del retardo interno (si latency sube en caliente)
        int sidechainChannels = 0;     ///< bus de sidechain que declara (PluginDescription::sidechainChannels)
        bool generator = false;        ///< emite 1,0 en sus lanes Main (generador: T21)
        bool zeroCost = false;         ///< no hace nada en process() salvo contar (medidas de coste nulo)
        float gain = 1.0f;             ///< ganancia de la salida procesada (p. ej. -1: polaridad invertida, T11)
        int* destroyCounter = nullptr; ///< se incrementa en el destructor (retiro de instancias)
        bool nonFinite = false;        ///< deja un NaN, un +Inf y un -Inf en cada bloque de salida (saneado, c)
    };

    explicit FakePlugin(Config config);
    ~FakePlugin() override;

    const PluginDescription& description() const noexcept override
    {
        return description_;
    }
    ParameterModel& parameters() noexcept override
    {
        return parameters_;
    }
    bool prepare(const ProcessSetup& setup) override;
    void release() override;
    void process(AudioBlock& io, std::span<const ParamEvent> recallEvents) noexcept override;
    int latencySamples() const noexcept override
    {
        return latency_.load(std::memory_order_relaxed);
    }
    std::optional<PluginState> getState() override
    {
        return std::nullopt;
    }
    bool setState(const PluginState&) override
    {
        return false;
    }
    bool hasEditor() const override
    {
        return false;
    }

    /// Cambia la latencia reportada (y el retardo que aplica, recortado a la capacidad).
    void setLatency(int latency) noexcept
    {
        latency_.store(latency, std::memory_order_relaxed);
    }

    int prepareCount() const noexcept
    {
        return prepareCount_;
    }
    int releaseCount() const noexcept
    {
        return releaseCount_;
    }
    /// Eventos de recall recibidos en process() (todas las llamadas).
    int recallEventCount() const noexcept
    {
        return recallEvents_.load(std::memory_order_relaxed);
    }
    /// Valor del último evento de recall recibido.
    float lastRecallValue() const noexcept
    {
        return lastRecallValue_.load(std::memory_order_relaxed);
    }
    int processCount() const noexcept
    {
        return processCount_.load(std::memory_order_relaxed);
    }
    const ProcessSetup& lastSetup() const noexcept
    {
        return setup_;
    }
    int lastBlockChannels() const noexcept
    {
        return lastBlockChannels_;
    }
    int layoutErrors() const noexcept
    {
        return layoutErrors_;
    }
    std::span<const ImpulseHit> mainHits() const noexcept
    {
        return {mainHits_.data(), static_cast<std::size_t>(mainHitCount_)};
    }
    std::span<const ImpulseHit> sidechainHits() const noexcept
    {
        return {sidechainHits_.data(), static_cast<std::size_t>(sidechainHitCount_)};
    }
    float sidechainPeak() const noexcept
    {
        return sidechainPeak_;
    }

private:
    static constexpr int kMaxHits = 16;

    PluginDescription description_;
    NullParameterModel parameters_;
    Config config_;
    std::atomic<int> latency_;
    ProcessSetup setup_;
    int prepareCount_ = 0;
    int releaseCount_ = 0;
    std::atomic<int> processCount_{0};
    std::atomic<int> recallEvents_{0};
    std::atomic<float> lastRecallValue_{0.0f};
    int lastBlockChannels_ = 0;
    int layoutErrors_ = 0;
    std::int64_t position_ = 0;
    std::array<ImpulseHit, kMaxHits> mainHits_{};
    std::array<ImpulseHit, kMaxHits> sidechainHits_{};
    int mainHitCount_ = 0;
    int sidechainHitCount_ = 0;
    float sidechainPeak_ = 0.0f;
    std::vector<float> ring_; ///< setup_.numChannels anillos de ringSize_ muestras
    std::uint32_t ringSize_ = 1;
    std::uint32_t writePos_ = 0;
};
} // namespace backlinedsp::test
