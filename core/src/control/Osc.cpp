// OSC mínimo (WS-018) sobre juce_osc. Ver Osc.h.
// La recepción usa la variante RealtimeCallback de JUCE: el callback corre en el hilo de red de OSCReceiver (no en el
// de mensajes, que en un motor headless puede no estar bombeando), interpreta la dirección y hace tryPush.

#include "backlinedsp/control/Osc.h"

#include "control/OscBindAddress.h"

#include "audio/SpscQueue.h"

#include <juce_osc/juce_osc.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>

namespace backlinedsp
{
namespace
{
constexpr std::size_t kOscQueueCapacity = 1024;

/// Entero de un argumento OSC (int32, o float redondeado: muchos mandos envían todo como float).
std::optional<std::int32_t> argAsInt(const juce::OSCMessage& message)
{
    if (message.size() < 1)
        return std::nullopt;
    if (message[0].isInt32())
        return message[0].getInt32();
    if (message[0].isFloat32())
        return static_cast<std::int32_t>(std::lround(message[0].getFloat32()));
    return std::nullopt;
}

std::optional<float> argAsFloat(const juce::OSCMessage& message)
{
    if (message.size() < 1)
        return std::nullopt;
    if (message[0].isFloat32())
        return message[0].getFloat32();
    if (message[0].isInt32())
        return static_cast<float>(message[0].getInt32());
    return std::nullopt;
}

bool startsWith(const std::string& text, const char* prefix)
{
    return text.rfind(prefix, 0) == 0;
}
} // namespace

struct OscEndpoint::Impl : public juce::OSCReceiver::Listener<juce::OSCReceiver::RealtimeCallback>
{
    Impl() : queue(kOscQueueCapacity)
    {
    }

    /// @thread hilo de red de OSCReceiver. Sólo interpreta y encola.
    void oscMessageReceived(const juce::OSCMessage& message) override
    {
        const std::string address = message.getAddressPattern().toString().toStdString();
        OscMessage out;
        if (address == "/ws/snapshot/recall")
        {
            const auto value = argAsInt(message);
            if (!value || *value <= 0)
                return;
            out.kind = OscMessage::Kind::SnapshotRecall;
            out.integer = *value;
        }
        else if (address == "/ws/snapshot/step")
        {
            const auto value = argAsInt(message);
            if (!value || *value == 0)
                return;
            out.kind = OscMessage::Kind::SnapshotStep;
            out.integer = *value < 0 ? -1 : 1;
        }
        else if (startsWith(address, "/ws/param/"))
        {
            // /ws/param/<nodeId>/<paramId>
            const auto rest = address.substr(10);
            const auto slash = rest.find('/');
            if (slash == std::string::npos)
                return;
            const auto plugin = parsePluginId(std::string_view(rest).substr(0, slash));
            const auto param = parseParamId(std::string_view(rest).substr(slash + 1));
            const auto value = argAsFloat(message);
            if (!plugin || !param || !value || !std::isfinite(*value))
                return;
            out.kind = OscMessage::Kind::ParamSet;
            out.plugin = *plugin;
            out.param = *param;
            out.value = std::clamp(*value, 0.0f, 1.0f);
        }
        else
            return;
        if (!queue.tryPush(out))
            dropped.fetch_add(1, std::memory_order_relaxed);
    }

    void oscBundleReceived(const juce::OSCBundle& bundle) override
    {
        for (const auto& element : bundle)
        {
            if (element.isMessage())
                oscMessageReceived(element.getMessage());
            else if (element.isBundle())
                oscBundleReceived(element.getBundle());
        }
    }

    audio_detail::SpscQueue<OscMessage> queue;
    std::atomic<std::uint64_t> dropped{0};
    std::unique_ptr<juce::DatagramSocket> socket; ///< uno nuevo por open(): un socket cerrado no se reutiliza
    juce::OSCReceiver receiver;
    juce::OSCSender sender;
    bool open = false;
    bool sending = false;
    std::uint16_t boundPort = 0;
    OscOpenFailure failure; ///< WS-334 (2a3): el fallo del último open()
};

OscEndpoint::OscEndpoint() : impl_(std::make_unique<Impl>())
{
}

OscEndpoint::~OscEndpoint()
{
    close();
}

std::string OscEndpoint::open(std::uint16_t inPort, const std::string& outHost, std::uint16_t outPort)
{
    close();
    impl_->failure = {};
    impl_->socket = std::make_unique<juce::DatagramSocket>();
    // WS-367 (a): costura de diagnóstico y de tests. `BACKLINEDSP_OSC_BIND_ADDRESS` (IPv4) cambia la dirección de
    // enlace; los tests la fijan a 127.0.0.1 para no abrir todas las interfaces (aviso del cortafuegos de Windows).
    // Sin ella, o con un valor no válido, todo sigue igual. Se lee aquí, al abrir, en el hilo principal.
    const auto fromEnv = juce::SystemStats::getEnvironmentVariable("BACKLINEDSP_OSC_BIND_ADDRESS", {}).toStdString();
    const juce::String bindAddress = oscBindAddress(inPort, fromEnv);
    if (!impl_->socket->bindToPort(inPort, bindAddress))
    {
        impl_->failure = {OscOpenFailure::Kind::InPortBusy, inPort, {}, 0};
        return "No se pudo abrir el puerto OSC UDP " + std::to_string(inPort) + " (¿está en uso?)";
    }
    impl_->boundPort = static_cast<std::uint16_t>(impl_->socket->getBoundPort());
    if (!impl_->receiver.connectToSocket(*impl_->socket))
    {
        impl_->socket->shutdown();
        impl_->failure = {OscOpenFailure::Kind::ReceiveFailed, impl_->boundPort, {}, 0};
        return "No se pudo iniciar la recepción OSC en el puerto " + std::to_string(impl_->boundPort);
    }
    impl_->receiver.addListener(impl_.get());
    impl_->open = true;

    if (!outHost.empty())
    {
        if (impl_->sender.connect(outHost, outPort))
            impl_->sending = true;
        else
        {
            const auto port = impl_->boundPort;
            close();
            impl_->failure = {OscOpenFailure::Kind::OutputFailed, port, outHost, outPort};
            return "No se pudo abrir la salida OSC hacia " + outHost + ":" + std::to_string(outPort) + " (entrada " +
                   std::to_string(port) + " cerrada)";
        }
    }
    return {};
}

const OscOpenFailure& OscEndpoint::lastFailure() const noexcept
{
    return impl_->failure;
}

void OscEndpoint::close()
{
    if (impl_->sending)
        impl_->sender.disconnect();
    if (impl_->open)
    {
        impl_->receiver.removeListener(impl_.get());
        impl_->receiver.disconnect();
        impl_->socket->shutdown();
    }
    impl_->open = false;
    impl_->sending = false;
    impl_->boundPort = 0;
}

bool OscEndpoint::isOpen() const noexcept
{
    return impl_->open;
}

std::uint16_t OscEndpoint::inPort() const noexcept
{
    return impl_->boundPort;
}

std::size_t OscEndpoint::drain(const std::function<void(const OscMessage&)>& handler, std::size_t maxMessages)
{
    std::size_t count = 0;
    OscMessage message;
    while (count < maxMessages && impl_->queue.tryPop(message))
    {
        handler(message);
        ++count;
    }
    return count;
}

void OscEndpoint::sendActiveSnapshot(SnapshotId id, std::string_view name)
{
    if (!impl_->sending)
        return;
    juce::OSCMessage message("/ws/snapshot/active");
    message.addInt32(static_cast<juce::int32>(id.value));
    message.addString(juce::String::fromUTF8(name.data(), static_cast<int>(name.size())));
    impl_->sender.send(message);
}

std::uint64_t OscEndpoint::dropped() const noexcept
{
    return impl_->dropped.load(std::memory_order_relaxed);
}
} // namespace backlinedsp
