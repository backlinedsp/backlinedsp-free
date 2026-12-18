// WS-022: sondas asíncronas de dispositivo (DeviceProber) con una descripción simulada que se puede bloquear: nunca
// bloquean a quien pide, entregan sólo dentro de deliver() en el hilo que la llama, vencen a su tiempo máximo y se
// cancelan. Sin COM ni drivers. Nombres de TEST_CASE en ASCII.

#include "audio/DeviceProber.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::audio_detail;
using Clock = std::chrono::steady_clock;

namespace
{
class Gate
{
public:
    void wait()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return open_; });
    }
    void release()
    {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            open_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool open_ = false;
};

AudioDeviceSetup setup(const std::string& output)
{
    AudioDeviceSetup s;
    s.backend = "Fake";
    s.outputDevice = output;
    return s;
}

/// Espera (sin bloquear el hilo de sondas) hasta que `done` sea cierto o pase `limit`.
template <typename Pred> bool waitUntil(Pred done, std::chrono::milliseconds limit = std::chrono::milliseconds(3000))
{
    const auto deadline = Clock::now() + limit;
    while (!done())
    {
        if (Clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

double msSince(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}
} // namespace

TEST_CASE("audio ws022: probeAsync returns at once while the device thread is blocked", "[audio][ws022][probe]")
{
    Gate gate;
    std::atomic<int> calls{0};
    DeviceProber prober(
        [&](const AudioDeviceSetup& s)
        {
            ++calls;
            gate.wait();
            AudioDeviceDescription d;
            d.backend = s.backend;
            d.outputDevice = s.outputDevice;
            d.outputNames = {"L", "R"};
            return d;
        },
        5000, false);

    std::vector<DeviceProbeResult> results;
    const auto t0 = Clock::now();
    const auto id = prober.start(setup("Out"), [&](const DeviceProbeResult& r) { results.push_back(r); });
    CHECK(msSince(t0) < 50.0);
    CHECK(id != 0);
    REQUIRE(waitUntil([&] { return calls.load() == 1; }));

    // Con el driver "colgado", quien pide sigue libre y no recibe nada todavía.
    CHECK(prober.deliver() == 0);
    CHECK(results.empty());
    CHECK(prober.pending() == 1);

    gate.release();
    REQUIRE(waitUntil([&] { return prober.deliver() == 1; }));
    REQUIRE(results.size() == 1);
    CHECK(results[0].id == id);
    CHECK(results[0].status == ProbeStatus::Ok);
    CHECK(results[0].description.outputNames == std::vector<std::string>{"L", "R"});
    CHECK(results[0].elapsedMs > 0.0);
    CHECK(prober.pending() == 0);
}

TEST_CASE("audio ws022: probe callbacks run only inside deliver on the pumping thread", "[audio][ws022][probe]")
{
    std::atomic<int> calls{0};
    DeviceProber prober(
        [&](const AudioDeviceSetup&)
        {
            ++calls;
            return AudioDeviceDescription{};
        },
        5000, false);
    std::thread::id where;
    int callbacks = 0;
    prober.start(setup("Out"),
                 [&](const DeviceProbeResult&)
                 {
                     where = std::this_thread::get_id();
                     ++callbacks;
                 });
    REQUIRE(waitUntil([&] { return calls.load() == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(callbacks == 0); // terminado en el hilo de sondas, pero sin entregar
    CHECK(prober.deliver() == 1);
    CHECK(callbacks == 1);
    CHECK(where == std::this_thread::get_id());
    CHECK(prober.deliver() == 0);
}

TEST_CASE("audio ws022: a probe that exceeds the time limit is delivered as TimedOut and the late result is dropped",
          "[audio][ws022][probe]")
{
    Gate gate;
    std::atomic<bool> finished{false};
    DeviceProber prober(
        [&](const AudioDeviceSetup&)
        {
            gate.wait();
            finished = true;
            return AudioDeviceDescription{};
        },
        100, false);
    std::vector<DeviceProbeResult> results;
    prober.start(setup("Hung"), [&](const DeviceProbeResult& r) { results.push_back(r); });
    CHECK(prober.deliver() == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(prober.deliver() == 1);
    REQUIRE(results.size() == 1);
    CHECK(results[0].status == ProbeStatus::TimedOut);
    CHECK(results[0].description.outputDevice == "Hung");
    CHECK(results[0].description.error.find("100 ms") != std::string::npos);
    CHECK(results[0].elapsedMs >= 100.0);

    gate.release();
    REQUIRE(waitUntil([&] { return prober.lateResultsDropped() == 1; }));
    CHECK(finished.load());
    CHECK(prober.deliver() == 0);
    CHECK(results.size() == 1);
}

TEST_CASE("audio ws022: probes queued behind a hung one also time out without running", "[audio][ws022][probe]")
{
    Gate gate;
    std::atomic<int> calls{0};
    DeviceProber prober(
        [&](const AudioDeviceSetup&)
        {
            ++calls;
            gate.wait();
            return AudioDeviceDescription{};
        },
        150, false);
    std::vector<DeviceProbeResult> results;
    const auto record = [&](const DeviceProbeResult& r) { results.push_back(r); };
    prober.start(setup("First"), record);
    prober.start(setup("Second"), record);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(prober.deliver() == 2);
    REQUIRE(results.size() == 2);
    CHECK(results[0].status == ProbeStatus::TimedOut);
    CHECK(results[1].status == ProbeStatus::TimedOut);

    gate.release();
    REQUIRE(waitUntil([&] { return prober.lateResultsDropped() == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(calls.load() == 1); // la segunda nunca llegó al driver
}

TEST_CASE("audio ws022: queued probes wait their turn behind healthy ones instead of timing out",
          "[audio][ws022][probe]")
{
    // Como `audio.listDevices` con `detail` en WASAPI exclusivo: varias descripciones lentas pero sanas en cola. El
    // plazo cuenta dentro del driver, así que ninguna vence aunque la última espere más que el plazo.
    std::atomic<int> calls{0};
    DeviceProber prober(
        [&](const AudioDeviceSetup&)
        {
            ++calls;
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            return AudioDeviceDescription{};
        },
        100, false);
    std::vector<DeviceProbeResult> results;
    const auto t0 = Clock::now();
    for (int i = 0; i < 4; ++i)
        prober.start(setup("Out " + std::to_string(i)), [&](const DeviceProbeResult& r) { results.push_back(r); });
    REQUIRE(waitUntil(
        [&]
        {
            prober.deliver();
            return results.size() == 4;
        }));
    CHECK(msSince(t0) >= 200.0); // la cola duró más que el plazo de 100 ms
    for (const auto& r : results)
        CHECK(r.status == ProbeStatus::Ok);
    CHECK(calls.load() == 4);
    CHECK(results.back().elapsedMs > 100.0);
}

TEST_CASE("audio ws022: a cancelled probe never calls back", "[audio][ws022][probe]")
{
    Gate gate;
    std::atomic<int> calls{0};
    DeviceProber prober(
        [&](const AudioDeviceSetup&)
        {
            ++calls;
            gate.wait();
            return AudioDeviceDescription{};
        },
        5000, false);
    int callbacks = 0;
    const auto count = [&](const DeviceProbeResult&) { ++callbacks; };
    const auto running = prober.start(setup("Running"), count);
    const auto queued = prober.start(setup("Queued"), count);
    const auto kept = prober.start(setup("Kept"), count);
    REQUIRE(waitUntil([&] { return calls.load() == 1; }));

    CHECK(prober.cancel(running)); // en curso: el resultado se descartará
    CHECK(prober.cancel(queued));  // en cola: no llega a ejecutarse
    CHECK_FALSE(prober.cancel(queued));
    CHECK_FALSE(prober.cancel(12345));
    CHECK(prober.pending() == 1);

    gate.release();
    REQUIRE(waitUntil([&] { return prober.deliver() == 1; }));
    CHECK(callbacks == 1); // sólo `kept`
    CHECK(calls.load() == 2);
    CHECK(prober.lateResultsDropped() == 1);
    CHECK_FALSE(prober.cancel(kept)); // ya entregada
}

TEST_CASE("audio ws022: destroying the prober with pending probes calls nothing and waits for the running one",
          "[audio][ws022][probe]")
{
    Gate gate;
    std::atomic<int> calls{0};
    std::atomic<bool> finished{false};
    int callbacks = 0;
    std::thread releaser;
    {
        DeviceProber prober(
            [&](const AudioDeviceSetup&)
            {
                ++calls;
                gate.wait();
                finished = true;
                return AudioDeviceDescription{};
            },
            5000, false);
        // WS-325: si un REQUIRE falla antes de lanzar `releaser`, nadie abriría la compuerta y el destructor de
        // `prober` esperaría hasta el timeout de ctest. La guarda se declara después de `prober` (se destruye antes que
        // él) y, sólo si `releaser` no llegó a lanzarse, abre la compuerta. En el camino normal no hace nada.
        struct OpenGateIfNotReleased
        {
            Gate& gate;
            const std::thread& releaser;
            ~OpenGateIfNotReleased()
            {
                if (!releaser.joinable())
                    gate.release();
            }
        } openGate{gate, releaser};
        prober.start(setup("A"), [&](const DeviceProbeResult&) { ++callbacks; });
        prober.start(setup("B"), [&](const DeviceProbeResult&) { ++callbacks; });
        REQUIRE(waitUntil([&] { return calls.load() == 1; }));
        releaser = std::thread(
            [&]
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                gate.release();
            });
    } // el destructor espera a la descripción en curso y no entrega nada
    CHECK(finished.load());
    releaser.join();
    CHECK(callbacks == 0);
    CHECK(calls.load() == 1);
}

TEST_CASE("audio ws022: an exception while describing becomes a Failed result", "[audio][ws022][probe]")
{
    DeviceProber prober([](const AudioDeviceSetup&) -> AudioDeviceDescription
                        { throw std::runtime_error("driver roto"); }, 5000, false);
    std::vector<DeviceProbeResult> results;
    prober.start(setup("Out"), [&](const DeviceProbeResult& r) { results.push_back(r); });
    REQUIRE(waitUntil([&] { return prober.deliver() == 1; }));
    REQUIRE(results.size() == 1);
    CHECK(results[0].status == ProbeStatus::Failed);
    CHECK(results[0].description.error.find("driver roto") != std::string::npos);
}
