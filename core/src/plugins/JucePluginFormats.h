#pragma once

// Formatos VST3 y AU sobre el host de JUCE (WS-012). Sin cabeceras de JUCE. No es API pública: el motor los obtiene con
// createBuiltInPluginFormats() (PluginFormat.h).

#include "backlinedsp/plugins/PluginFormat.h"

#include <memory>
#include <string_view>

namespace backlinedsp::plugins_detail
{
/// `PluginState::codec` de cada formato JUCE (ADR-0004 §5).
inline constexpr std::string_view kVst3StateCodec = "juce.vst3";
inline constexpr std::string_view kAudioUnitStateCodec = "juce.au";

/// Formato VST3. nullptr si JUCE se compiló sin JUCE_PLUGINHOST_VST3.
/// @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<PluginFormat> createJuceVst3Format();

/// Formato AU (sólo macOS); nullptr en el resto de plataformas o sin JUCE_PLUGINHOST_AU.
/// @thread main @owner el llamante recibe la propiedad @blocking no
std::unique_ptr<PluginFormat> createJuceAudioUnitFormat();
} // namespace backlinedsp::plugins_detail
