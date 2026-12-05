#pragma once

// Tipos de hosting comunes a VST3, AU y CLAP (LV2 post-v1): referencia estable (ADR-0004 §4), descripción del escáner,
// estado opaco (ADR-0004 §5) y formato de proceso.

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
/// Formato de plugin. @thread any @owner valor @blocking rt
enum class PluginFormatId : std::uint8_t
{
    Vst3,
    AudioUnit,
    Clap,
    Lv2 ///< post-v1
};

/// Nombre en sesión y protocolo: "VST3", "AU", "CLAP", "LV2". @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::string_view toString(PluginFormatId format) noexcept
{
    switch (format)
    {
    case PluginFormatId::Vst3:
        return "VST3";
    case PluginFormatId::AudioUnit:
        return "AU";
    case PluginFormatId::Clap:
        return "CLAP";
    case PluginFormatId::Lv2:
        return "LV2";
    }
    return {};
}

/// Inverso de toString(PluginFormatId). @thread any @owner valor @blocking rt
[[nodiscard]] constexpr std::optional<PluginFormatId> parsePluginFormat(std::string_view text) noexcept
{
    for (auto format : {PluginFormatId::Vst3, PluginFormatId::AudioUnit, PluginFormatId::Clap, PluginFormatId::Lv2})
        if (toString(format) == text)
            return format;
    return std::nullopt;
}

/// Referencia estable a un plugin, igual que `ref` en la sesión (ADR-0004 §4). `uid`: class ID de VST3, id de CLAP o
/// "tipo:subtipo:fabricante" de AU. `path` con raíz simbólica ($VST3, $CLAP…) y separador "/"; vacío en AU.
/// @thread any @owner valor @blocking no
struct PluginRef
{
    PluginFormatId format = PluginFormatId::Vst3;
    std::string uid;
    std::string name;
    std::string vendor;
    std::string version;
    std::string path;
};

/// WS-115: tamaño natural y límites del editor de un plugin, en píxeles lógicos, a escala de contenido 1, sin la barra
/// de host ni el marco nativo de la ventana. Un editor no redimensionable tiene min = max = natural; en uno
/// redimensionable `maxWidth`/`maxHeight` = 0 es «sin límite». `scalable`: el editor ofrece escala de contenido (VST3
/// IPlugViewContentScaleSupport, CLAP gui.set_scale en Windows, editores JUCE internos) y respondió a la prueba.
/// @thread any @owner valor @blocking no
struct EditorSize
{
    int width = 0;
    int height = 0;
    bool resizable = false;
    int minWidth = 0;
    int minHeight = 0;
    int maxWidth = 0; ///< 0 = sin límite (sólo redimensionables)
    int maxHeight = 0;
    bool scalable = false;

    friend bool operator==(const EditorSize&, const EditorSize&) = default;
};

/// Lo que el escáner sabe de un plugin sin instanciarlo en el motor (caché del catálogo, WS-013).
/// @thread any @owner valor @blocking no
struct PluginDescription
{
    PluginRef ref;
    std::string category; ///< categoría del fabricante ("Fx|EQ", "audio-effect"…)
    int numInputs = 0;    ///< canales del bus principal por defecto
    int numOutputs = 0;
    bool hasEditor = false;
    bool isInstrument = false;
    bool acceptsMidi = false;
    std::string absolutePath;  ///< ruta real en esta máquina (no se persiste en la sesión)
    std::int64_t fileSize = 0; ///< firma de caché: ruta + fecha + tamaño
    std::int64_t fileModifiedUnixMs = 0;
    int sidechainChannels = 0; ///< canales del bus de sidechain que declara el plugin; 0 = sin bus (ADR-0006 §3)
    // WS-048 (a): latencia medida por el escáner al describir el plugin.
    int latencySamples48k = -1;           ///< latencia a 48 kHz y bloques de 64; -1 = no se pudo medir
    bool latencyVariesWithBuffer = false; ///< cambia al preparar con bloques de 128
    /// WS-115: caché del tamaño del editor, medido por el motor (en frío o al primer editor.open) y guardado en el
    /// catálogo para este archivo y versión; el escáner no lo rellena y un archivo nuevo o cambiado lo pierde.
    std::optional<EditorSize> editorSize;
};

/// Estado opaco del plugin. El blob manda sobre los parámetros proyectados (ADR-0004 §5). `codec`: "juce.vst3",
/// "juce.au" o "clap.state". @thread any @owner valor @blocking no
struct PluginState
{
    std::string codec;
    std::vector<std::byte> data;
};

/// Formato de proceso de una instancia. v1: el plugin trabaja con el ancho del canal (1 o 2) en entrada y en salida;
/// si no acepta ese ancho, la carga falla con `plugin.layoutUnsupported`. Sidechain (ADR-0006 §3): un plugin que
/// declara bus de sidechain se prepara siempre con él, aunque no tenga key (recibe silencio), para que conectar una key
/// no obligue a re-preparar. Con sidechainChannels > 0, el AudioBlock de PluginInstance::process() lleva primero las
/// numChannels lanes Main y a continuación las sidechainChannels lanes de Sidechain; la salida queda en las Main.
/// @thread main @owner valor @blocking no
struct ProcessSetup
{
    double sampleRate = 48000.0;
    int maxBlockSize = 64;
    int numChannels = 2;
    int sidechainChannels = 0; ///< 0 = sin bus de sidechain; si no, su ancho (1 o 2 en v1)
};
} // namespace backlinedsp
