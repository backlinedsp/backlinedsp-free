#pragma once

// Renderer "passthrough" de prueba (WS-010): suma la entrada física N en la salida física N con una ganancia. Sustituye
// al grafo (WS-011) en los tests y en el test de integración. No es API pública.

#include "backlinedsp/audio/AudioEngine.h"

#include <atomic>
#include <cstdint>

namespace backlinedsp::audio_detail
{
/// @thread prepareToRender/releaseRender: main; render: audio; contadores y ganancia: any
/// @owner quien lo registre en AudioEngine::setRenderer() @blocking ver métodos
class PassthroughRenderer final : public AudioRenderer
{
public:
    /// @thread main @owner valor @blocking no
    explicit PassthroughRenderer(float gain = 1.0f) noexcept;

    void prepareToRender(const RenderSpec& spec) override;
    void render(const DeviceBlock& block) noexcept override;
    void releaseRender() override;

    /// Ganancia lineal aplicada a la copia (0 = salida en silencio). @thread any @owner valor @blocking rt
    void setGain(float gain) noexcept;

    /// @thread any @owner valor @blocking rt
    [[nodiscard]] int prepareCount() const noexcept;
    [[nodiscard]] int releaseCount() const noexcept;
    [[nodiscard]] std::uint64_t renderedBlocks() const noexcept;
    /// Último formato recibido en prepareToRender(). @thread main @owner valor @blocking rt
    [[nodiscard]] RenderSpec lastSpec() const noexcept;

private:
    std::atomic<float> gain_;
    std::atomic<int> prepareCount_{0};
    std::atomic<int> releaseCount_{0};
    std::atomic<std::uint64_t> renderedBlocks_{0};
    RenderSpec lastSpec_{};
};
} // namespace backlinedsp::audio_detail
