#pragma once

// WS-081: valores que guarda un snapshot (o que tiene la sesión viva) en tipos puros, para calcular "qué cambiará" y
// "cambios desde el recall" sin tocar el motor. Los snapshots los traen de `snapshots.<id>.{channels,plugins,sends}`
// del documento de estado (WS-025 b); el estado vivo lo arma la proyección con los canales, los plugins, los envíos y
// los parámetros que ya conoce la fuente. Sin JUCE.

#include "backlinedsp/Ids.h"

#include <string>
#include <vector>

namespace backlinedsp::ui
{
struct ValueChannel
{
    ChannelId id;
    float gainDb = 0.0f;
    bool mute = false;
    friend bool operator==(const ValueChannel&, const ValueChannel&) = default;
};

struct ValueParam
{
    ParamId id;
    float value = 0.0f; ///< normalizado 0..1
    /// Sólo en el estado vivo (para la tolerancia y el nombre del cambio); en un snapshot vale 0 y vacío.
    int steps = 0; ///< 0 = continuo; n > 0 = n pasos
    std::string name;
    friend bool operator==(const ValueParam&, const ValueParam&) = default;
};

struct ValuePlugin
{
    PluginId id;
    bool bypass = false;
    std::vector<ValueParam> params;
    friend bool operator==(const ValuePlugin&, const ValuePlugin&) = default;
};

struct ValueSend
{
    NodeId id;
    float gainDb = 0.0f;
    bool mute = false;
    friend bool operator==(const ValueSend&, const ValueSend&) = default;
};

struct SnapshotValues
{
    std::vector<ValueChannel> channels;
    std::vector<ValuePlugin> plugins;
    std::vector<ValueSend> sends;
    friend bool operator==(const SnapshotValues&, const SnapshotValues&) = default;
};
} // namespace backlinedsp::ui
