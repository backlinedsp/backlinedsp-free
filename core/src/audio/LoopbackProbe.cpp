// Medida de loopback de latencia (WS-054). Ver LoopbackProbe.h.

#include "audio/LoopbackProbe.h"

#include <algorithm>
#include <cmath>

namespace backlinedsp::audio_detail
{
namespace
{
std::int64_t samplesFor(double sampleRate, int ms) noexcept
{
    return std::max<std::int64_t>(1, std::llround(sampleRate * static_cast<double>(ms) / 1000.0));
}
} // namespace

float loopbackLevelDb(float linear) noexcept
{
    if (!std::isfinite(linear) || linear <= 1.0e-7f)
        return kLoopbackSilenceDb;
    return std::max(kLoopbackSilenceDb, 20.0f * std::log10(linear));
}

LoopbackProbe::LoopbackProbe(AudioRenderer* inner) noexcept : inner_(inner)
{
}

void LoopbackProbe::setInner(AudioRenderer* inner) noexcept
{
    inner_ = inner;
}

// --- AudioRenderer ------------------------------------------------------------------------------------------------

void LoopbackProbe::prepareToRender(const RenderSpec& spec)
{
    abortFromMain();
    const double rate = spec.sampleRate > 0.0 ? spec.sampleRate : 48000.0;
    maxBlock_ = std::max(1, spec.maxBlockSize);
    preSilence_ = samplesFor(rate, kLoopbackPreSilenceMs);
    noiseWindow_ = std::max<std::int64_t>(1, preSilence_ / 2);
    listen_ = samplesFor(rate, kLoopbackListenMs);
    budget_ = samplesFor(rate, kLoopbackBudgetMs);
    peakWindow_ = samplesFor(rate, kLoopbackPeakWindowMs);
    rampStep_ = 1.0f / static_cast<float>(samplesFor(rate, kLoopbackRampMs));
    inputTable_.assign(static_cast<std::size_t>(std::max(0, spec.numInputs)), nullptr);
    scratchInput_.assign(static_cast<std::size_t>(maxBlock_), 0.0f);
    gains_.assign(static_cast<std::size_t>(maxBlock_), 1.0f);
    probeOut_.assign(static_cast<std::size_t>(maxBlock_), 0.0f);
    prepared_ = true;
    if (inner_ != nullptr)
        inner_->prepareToRender(spec);
}

void LoopbackProbe::releaseRender()
{
    abortFromMain();
    prepared_ = false;
    if (inner_ != nullptr)
        inner_->releaseRender();
}

void LoopbackProbe::abortFromMain() noexcept
{
    // Callback parado (contrato de AudioRenderer): main puede escribir el estado del audio sin carreras.
    const auto phase = phase_.load(std::memory_order_acquire);
    if (phase == Phase::Armed || phase == Phase::Running)
    {
        LoopbackMeasurement aborted;
        aborted.ticket = phase == Phase::Running ? cfg_.ticket : config_.ticket;
        aborted.outcome = LoopbackOutcome::Aborted;
        aborted.outputChannel = phase == Phase::Running ? cfg_.outputChannel : config_.outputChannel;
        aborted.inputChannel = phase == Phase::Running ? cfg_.inputChannel : config_.inputChannel;
        aborted.elapsedSamples = phase == Phase::Running ? pos_ : 0;
        result_ = aborted;
        phase_.store(Phase::Finished, std::memory_order_release);
    }
    gain_ = 1.0f;
    stage_ = Stage::PreSilence;
}

void LoopbackProbe::render(const DeviceBlock& block) noexcept
{
    auto phase = phase_.load(std::memory_order_acquire);
    if (phase == Phase::Armed)
    {
        auto expected = Phase::Armed;
        if (phase_.compare_exchange_strong(expected, Phase::Running, std::memory_order_acq_rel) && begin(block))
            phase = Phase::Running;
        else
            phase = phase_.load(std::memory_order_acquire);
    }
    if (phase != Phase::Running)
    {
        if (inner_ != nullptr)
            inner_->render(block);
        return;
    }
    runBlock(block);
}

// --- Medida (main) ------------------------------------------------------------------------------------------------

bool LoopbackProbe::start(const LoopbackConfig& config) noexcept
{
    if (!prepared_ || phase_.load(std::memory_order_acquire) != Phase::Idle)
        return false;
    config_ = config;
    config_.levelDb = std::clamp(config.levelDb, kLoopbackMinLevelDb, kLoopbackMaxLevelDb);
    config_.repetitions = std::clamp(config.repetitions, 1, kLoopbackMaxRepetitions);
    cancel_.store(false, std::memory_order_relaxed);
    phase_.store(Phase::Armed, std::memory_order_release);
    return true;
}

LoopbackCancelResult LoopbackProbe::cancel() noexcept
{
    auto expected = Phase::Armed;
    if (phase_.compare_exchange_strong(expected, Phase::Idle, std::memory_order_acq_rel))
        return LoopbackCancelResult::Cancelled;
    if (expected == Phase::Running)
    {
        cancel_.store(true, std::memory_order_release);
        return LoopbackCancelResult::Requested;
    }
    return LoopbackCancelResult::NotRunning;
}

std::optional<LoopbackMeasurement> LoopbackProbe::poll() noexcept
{
    if (phase_.load(std::memory_order_acquire) != Phase::Finished)
        return std::nullopt;
    const LoopbackMeasurement result = result_;
    phase_.store(Phase::Idle, std::memory_order_release);
    return result;
}

bool LoopbackProbe::busy() const noexcept
{
    return phase_.load(std::memory_order_acquire) != Phase::Idle;
}

// --- Medida (audio) -----------------------------------------------------------------------------------------------

bool LoopbackProbe::begin(const DeviceBlock& block) noexcept
{
    cfg_ = config_; // tras el CAS: main ya no escribe config_ hasta ver Idle otra vez
    result_ = LoopbackMeasurement{};
    result_.ticket = cfg_.ticket;
    result_.outputChannel = cfg_.outputChannel;
    result_.inputChannel = cfg_.inputChannel;
    const bool outputOpen = cfg_.outputChannel >= 0 && cfg_.outputChannel < block.numOutputs &&
                            block.outputs != nullptr && block.outputs[cfg_.outputChannel] != nullptr;
    const bool inputOpen = cfg_.inputChannel >= 0 && cfg_.inputChannel < block.numInputs && block.inputs != nullptr &&
                           block.inputs[cfg_.inputChannel] != nullptr;
    if (!outputOpen || !inputOpen || static_cast<std::size_t>(block.numInputs) > inputTable_.size())
    {
        result_.outcome = LoopbackOutcome::ChannelClosed;
        phase_.store(Phase::Finished, std::memory_order_release);
        return false;
    }
    amplitude_ = std::pow(10.0f, cfg_.levelDb / 20.0f);
    stage_ = Stage::PreSilence;
    gain_ = 1.0f;
    pos_ = 0;
    stageSamples_ = 0;
    noiseSum_ = 0.0;
    noiseCount_ = 0;
    maxSeen_ = 0.0f;
    minPeak_ = 0.0f;
    maxNoise_ = 0.0f;
    minConfidenceDb_ = 0.0f;
    return true;
}

void LoopbackProbe::runBlock(const DeviceBlock& block) noexcept
{
    const int n = block.numSamples;
    const bool fits = n <= maxBlock_ && static_cast<std::size_t>(block.numInputs) <= inputTable_.size() &&
                      cfg_.outputChannel < block.numOutputs && cfg_.inputChannel < block.numInputs &&
                      block.outputs[cfg_.outputChannel] != nullptr && block.inputs[cfg_.inputChannel] != nullptr;
    if (!fits)
    {
        // Bloque mayor de lo preparado o canal desaparecido: nunca pasa con AudioCallbackCore, que trocea a
        // maxBlockSize y fija la tabla de canales al abrir. Se suelta la salida sin rampa y se avisa.
        result_.outcome = LoopbackOutcome::Aborted;
        result_.elapsedSamples = pos_;
        gain_ = 1.0f;
        phase_.store(Phase::Finished, std::memory_order_release);
        if (inner_ != nullptr)
            inner_->render(block);
        return;
    }

    if (stage_ != Stage::FadeIn && cancel_.load(std::memory_order_acquire))
        endMeasurement(LoopbackOutcome::Cancelled);

    const float* in = block.inputs[cfg_.inputChannel];
    bool finished = false;
    for (int i = 0; i < n; ++i)
    {
        const float x = in[i];
        float out = 0.0f;
        switch (stage_)
        {
        case Stage::PreSilence:
            if (stageSamples_ >= preSilence_ - noiseWindow_)
            {
                noiseSum_ += static_cast<double>(x);
                noiseMin_ = noiseCount_ == 0 ? x : std::min(noiseMin_, x);
                noiseMax_ = noiseCount_ == 0 ? x : std::max(noiseMax_, x);
                ++noiseCount_;
            }
            if (++stageSamples_ >= preSilence_)
                stage_ = Stage::Emit;
            break;
        case Stage::Emit:
            finishNoise();
            out = amplitude_;
            emitPos_ = pos_;
            crossed_ = false;
            peak_ = 0.0f;
            maxSeen_ = 0.0f;
            stage_ = Stage::Listen;
            [[fallthrough]];
        case Stage::Listen:
        {
            const float v = std::fabs(x - dc_);
            maxSeen_ = std::max(maxSeen_, v);
            if (!crossed_)
            {
                if (v > threshold_)
                {
                    crossed_ = true;
                    crossPos_ = pos_;
                    peak_ = v;
                    peakPos_ = pos_;
                }
                else if (pos_ - emitPos_ >= listen_)
                    endMeasurement(LoopbackOutcome::NoSignal);
            }
            else
            {
                if (v > peak_)
                {
                    peak_ = v;
                    peakPos_ = pos_;
                }
                if (pos_ - crossPos_ >= peakWindow_)
                    recordRepetition();
            }
            break;
        }
        case Stage::FadeIn:
            break;
        }
        if (stage_ != Stage::FadeIn && pos_ + 1 >= budget_)
            endMeasurement(result_.repetitions > 0 ? LoopbackOutcome::Done : LoopbackOutcome::NoSignal);

        // Rampa del grafo en los dos canales: hacia 0 mientras se mide, hacia 1 al cerrar.
        if (stage_ == Stage::FadeIn)
            gain_ = std::min(1.0f, gain_ + rampStep_);
        else
            gain_ = std::max(0.0f, gain_ - rampStep_);
        gains_[static_cast<std::size_t>(i)] = gain_;
        probeOut_[static_cast<std::size_t>(i)] = out;
        scratchInput_[static_cast<std::size_t>(i)] = x * gain_;
        ++pos_;
        if (stage_ == Stage::FadeIn && gain_ >= 1.0f && !finished)
        {
            finished = true;
            for (int j = i + 1; j < n; ++j)
            {
                gains_[static_cast<std::size_t>(j)] = 1.0f;
                probeOut_[static_cast<std::size_t>(j)] = 0.0f;
                scratchInput_[static_cast<std::size_t>(j)] = in[j];
            }
            break;
        }
    }

    // El grafo ve la entrada elegida atenuada; el resto, tal cual.
    if (inner_ != nullptr)
    {
        for (int ch = 0; ch < block.numInputs; ++ch)
            inputTable_[static_cast<std::size_t>(ch)] = block.inputs[ch];
        inputTable_[static_cast<std::size_t>(cfg_.inputChannel)] = scratchInput_.data();
        const DeviceBlock inner{inputTable_.data(), block.numInputs, block.outputs, block.numOutputs, n,
                                block.blockIndex,   block.hostTimeNs};
        inner_->render(inner);
    }

    // La salida elegida: el grafo atenuado más la señal de prueba.
    float* out = block.outputs[cfg_.outputChannel];
    for (int i = 0; i < n; ++i)
        out[i] = out[i] * gains_[static_cast<std::size_t>(i)] + probeOut_[static_cast<std::size_t>(i)];

    if (finished)
    {
        result_.elapsedSamples = pos_;
        phase_.store(Phase::Finished, std::memory_order_release);
    }
}

void LoopbackProbe::finishNoise() noexcept
{
    if (noiseCount_ > 0)
    {
        dc_ = static_cast<float>(noiseSum_ / static_cast<double>(noiseCount_));
        noisePeak_ = std::max(noiseMax_ - dc_, dc_ - noiseMin_);
    }
    else
    {
        dc_ = 0.0f;
        noisePeak_ = 0.0f;
    }
    if (!std::isfinite(dc_) || !std::isfinite(noisePeak_))
    {
        dc_ = 0.0f;
        noisePeak_ = 1.0f; // entrada con NaN/Inf: el umbral queda tan alto que nada cruza (NoSignal)
    }
    threshold_ = std::max(kLoopbackThresholdOverNoise * noisePeak_, kLoopbackMinThreshold);
}

void LoopbackProbe::recordRepetition() noexcept
{
    const int index = result_.repetitions;
    result_.lagsSamples[static_cast<std::size_t>(index)] = static_cast<int>(peakPos_ - emitPos_);
    result_.repetitions = index + 1;
    const float confidence = loopbackLevelDb(peak_) - loopbackLevelDb(noisePeak_);
    minPeak_ = index == 0 ? peak_ : std::min(minPeak_, peak_);
    maxNoise_ = index == 0 ? noisePeak_ : std::max(maxNoise_, noisePeak_);
    minConfidenceDb_ = index == 0 ? confidence : std::min(minConfidenceDb_, confidence);
    if (result_.repetitions >= cfg_.repetitions)
    {
        endMeasurement(LoopbackOutcome::Done);
        return;
    }
    stage_ = Stage::PreSilence;
    stageSamples_ = 0;
    noiseSum_ = 0.0;
    noiseCount_ = 0;
}

void LoopbackProbe::endMeasurement(LoopbackOutcome outcome) noexcept
{
    result_.outcome = outcome;
    const int count = result_.repetitions;
    if (count > 0)
    {
        std::array<int, kLoopbackMaxRepetitions> sorted = result_.lagsSamples;
        std::sort(sorted.begin(), sorted.begin() + count);
        result_.latencySamples = sorted[static_cast<std::size_t>((count - 1) / 2)];
        result_.spreadSamples = sorted[static_cast<std::size_t>(count - 1)] - sorted[0];
    }
    if (outcome == LoopbackOutcome::Done)
    {
        result_.peakDb = loopbackLevelDb(minPeak_);
        result_.noiseFloorDb = loopbackLevelDb(maxNoise_);
        result_.confidenceDb = minConfidenceDb_;
    }
    else
    {
        // NoSignal (o cancelada): lo que se vio en la repetición en curso, para el diagnóstico.
        result_.peakDb = loopbackLevelDb(maxSeen_);
        result_.noiseFloorDb = loopbackLevelDb(stage_ == Stage::Listen ? noisePeak_ : maxNoise_);
        result_.confidenceDb = result_.peakDb - result_.noiseFloorDb;
    }
    stage_ = Stage::FadeIn;
}
} // namespace backlinedsp::audio_detail
