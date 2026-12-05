#pragma once

// WS-044: sesiones de prueba para la vista Cadena. Sin JUCE ni dispositivos.
//   ch1 "Voz"      in 1  out 1  chain [pl1 EQ voz, pl2 Comp voz]
//   ch2 "Bajo"     in 2  out 2  chain [pl3 Comp bajo, pl4 EQ bajo]
//   ch3 "Bus FX"   bus estereo   chain [pl5 Reverb]
//   ch4 "Guitarra" in 3  out 3  chain []

#include "backlinedsp/session/SessionModel.h"
#include "backlinedsp/ui/rack/MockEngine.h"

namespace chain_test
{
using namespace backlinedsp;
using namespace backlinedsp::ui;

inline PluginModel makePlugin(std::uint32_t id, const char* label)
{
    PluginModel p;
    p.id = PluginId{id};
    p.label = label;
    p.ref.name = label;
    return p;
}

inline ChannelModel makeChannel(std::uint32_t id, const char* name, int in, int out)
{
    ChannelModel c;
    c.id = ChannelId{id};
    c.name = name;
    if (in > 0)
        c.in = {in};
    if (out > 0)
        c.out = {out};
    return c;
}

inline SessionModel makeSession()
{
    SessionModel s;
    s.name = "Prueba";
    s.audio.sampleRate = 48000.0;
    auto ch1 = makeChannel(1, "Voz", 1, 1);
    ch1.chain = {PluginId{1}, PluginId{2}};
    auto ch2 = makeChannel(2, "Bajo", 2, 2);
    ch2.chain = {PluginId{3}, PluginId{4}};
    auto ch3 = makeChannel(3, "Bus FX", 0, 1);
    ch3.kind = ChannelKind::Bus;
    ch3.chain = {PluginId{5}};
    auto ch4 = makeChannel(4, "Guitarra", 3, 3);
    s.channels = {ch1, ch2, ch3, ch4};
    s.plugins = {makePlugin(1, "EQ voz"), makePlugin(2, "Comp voz"), makePlugin(3, "Comp bajo"),
                 makePlugin(4, "EQ bajo"), makePlugin(5, "Reverb")};
    s.nextId.ch = 5;
    s.nextId.pl = 6;
    return s;
}

inline constexpr ChannelId ch(std::uint32_t n)
{
    return ChannelId{n};
}
inline constexpr PluginId pl(std::uint32_t n)
{
    return PluginId{n};
}
inline NodeId plNode(std::uint32_t n)
{
    return makeNodeId(NodeSpace::Plugin, n);
}
inline NodeId inNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelInput, channel);
}
inline NodeId preNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelPre, channel);
}
inline NodeId trimNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelTrim, channel);
}
inline NodeId outNode(std::uint32_t channel)
{
    return makeNodeId(NodeSpace::ChannelOutput, channel);
}

inline Endpoint epIn()
{
    return {EndpointKind::In, 0};
}
inline Endpoint epPre()
{
    return {EndpointKind::Pre, 0};
}
inline Endpoint epPlugin(std::uint32_t n)
{
    return {EndpointKind::Plugin, n};
}
inline Endpoint epOther(std::uint32_t channel)
{
    return {EndpointKind::OtherIn, channel};
}
inline Endpoint epNode(std::uint32_t n)
{
    return {EndpointKind::Node, n};
}

inline ConnectionModel link(Endpoint from, Endpoint to, InputPort port = InputPort::Main)
{
    return {from, to, port};
}

/// Routing en paralelo de ch2: in -> pl3 -> pre  e  in -> pl4 -> pre.
inline void makeParallel(ChannelModel& c)
{
    c.routing = {link(epIn(), epPlugin(3)), link(epIn(), epPlugin(4)), link(epPlugin(3), epPre()),
                 link(epPlugin(4), epPre())};
}

inline std::unique_ptr<MockEngine> makeEngine(EditionLimits limits = EditionLimits::unlimited())
{
    return std::make_unique<MockEngine>(makeSession(), limits);
}

inline const ChannelView* viewOf(const RackState& st, ChannelId id)
{
    for (const auto& c : st.channels)
        if (c.id == id)
            return &c;
    return nullptr;
}
} // namespace chain_test
