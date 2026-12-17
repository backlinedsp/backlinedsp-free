#pragma once

// WS-333 (parte a): fuente de ejemplo EN INGLÉS para las capturas. El MockEngine imita a un plugin (parámetros
// «Ganancia», «Frecuencia»... con textos «Encendido», «Suave»...) y a un driver («Controlador MIDI de ejemplo») con
// literales en español que viven en código de producto (core/ui/src/rack/MockEngine.cpp; por diseño no se
// traducen allí). Para las capturas en inglés el arnés pone entre la vista y el motor un decorador que sólo
// reescribe esos dos datos de ejemplo (`pluginDetail` y `midiDevices`); todo lo demás se reenvía tal cual al MockEngine
// (CaptureSourceForward.inc, generado por un script del proyecto).
//
// Sólo se usa con el idioma de captura inglés (`CaptureSourceHolder`): en español la vista habla directamente con el
// MockEngine, como siempre, y las capturas salen píxel a píxel igual.

#include "CaptureSamples.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <memory>
#include <string>
#include <vector>

namespace backlinedsp::ui::capture_lang
{
/// Nombre de parámetro de ejemplo del MockEngine en inglés (con o sin prefijo de grupo «Grupo|Nombre»).
inline std::string englishParamName(const std::string& es)
{
    struct Pair
    {
        const char* es;
        const char* en;
    };
    static const Pair kNames[] = {
        {"Entrada", "Input"},
        {"Salida", "Output"},
        {"Frecuencia", "Frequency"},
        {"Ganancia", "Gain"},
        {"Q", "Q"},
        {"Ataque", "Attack"},
        {"Modo", "Mode"},
        {"Activo", "Active"},
        {"Interno", "Internal"},
        {"Reducci\xC3\xB3n", "Reduction"},
    };
    const auto bar = es.find('|');
    if (bar != std::string::npos)
    {
        std::string group = es.substr(0, bar);
        if (group.rfind("Banda ", 0) == 0)
            group = "Band " + group.substr(6);
        return group + "|" + englishParamName(es.substr(bar + 1));
    }
    for (const auto& p : kNames)
        if (es == p.es)
            return p.en;
    return es;
}

/// Texto de valor de ejemplo del MockEngine en inglés («Encendido», modos).
inline std::string englishParamText(const std::string& es)
{
    struct Pair
    {
        const char* es;
        const char* en;
    };
    static const Pair kTexts[] = {{"Encendido", "On"}, {"Apagado", "Off"}, {"Suave", "Soft"},
                                  {"Medio", "Medium"}, {"Duro", "Hard"},   {"Limitador", "Limiter"}};
    for (const auto& p : kTexts)
        if (es == p.es)
            return p.en;
    return es;
}

class CaptureSource final : public backlinedsp::ui::IRackSource, public backlinedsp::ui::IPluginLibrarySource
{
public:
    explicit CaptureSource(backlinedsp::ui::MockEngine& inner) : inner_(inner)
    {
        midi_ = inner_.midiDevices();
        for (auto& d : midi_)
        {
            if (d.name == "Controlador MIDI de ejemplo")
                d.name = "Example MIDI controller";
            else if (d.name == "Pedalera USB")
                d.name = "USB pedalboard";
        }
    }

    backlinedsp::ui::PluginDetail pluginDetail(backlinedsp::PluginId plugin) const override
    {
        auto d = inner_.pluginDetail(plugin);
        for (auto& p : d.params)
        {
            p.name = englishParamName(p.name);
            p.text = englishParamText(p.text);
        }
        return d;
    }
    const std::vector<backlinedsp::MidiDeviceInfo>& midiDevices() const override
    {
        return midi_;
    }

#include "CaptureSourceForward.inc"

private:
    backlinedsp::ui::MockEngine& inner_;
    std::vector<backlinedsp::MidiDeviceInfo> midi_;
};

/// Lo que la vista ve: el decorador en inglés, el propio MockEngine en cualquier otro idioma.
class CaptureSourceHolder
{
public:
    explicit CaptureSourceHolder(backlinedsp::ui::MockEngine& engine) : engine_(engine)
    {
        if (backlinedsp::i18n::language() == "en")
            wrapper_ = std::make_unique<CaptureSource>(engine);
    }
    backlinedsp::ui::IRackSource& get()
    {
        if (wrapper_)
            return *wrapper_;
        return engine_;
    }

private:
    backlinedsp::ui::MockEngine& engine_;
    std::unique_ptr<CaptureSource> wrapper_;
};
} // namespace backlinedsp::ui::capture_lang
