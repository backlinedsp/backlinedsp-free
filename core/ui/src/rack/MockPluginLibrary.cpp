#include "backlinedsp/ui/rack/MockPluginLibrary.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace backlinedsp::ui
{
namespace
{
constexpr const char* kVendors[8] = {"Aurora Audio",  "Brújula DSP",  "Cobalto Labs",  "Delta Sonic",
                                     "Eclipse Sound", "Faro Plugins", "Granito Audio", "Horizonte FX"};

/// WS-347: con la interfaz en inglés (idioma de captura), los nombres de ejemplo del catálogo simulado salen en inglés,
/// como la lista de WS-333 para el resto de datos de ejemplo. La lógica sigue comparando con el nombre base (español);
/// sólo cambia lo que se muestra. En español (y en cualquier otro idioma) no cambia nada.
std::string sampleText(const char* es)
{
    if (backlinedsp::i18n::language() != "en")
        return es;
    struct Pair
    {
        const char* es;
        const char* en;
    };
    static const Pair kEnglish[] = {
        {"Ecualizador Param\xC3\xA9trico", "Parametric EQ"},
        {"Compresor Cl\xC3\xA1sico", "Classic Compressor"},
        {"Limitador Transparente", "Transparent Limiter"},
        {"De-esser Suave", "Soft De-esser"},
        {"Reverb Sala", "Room Reverb"},
        {"Reverb Plato", "Plate Reverb"},
        {"Delay Cinta", "Tape Delay"},
        {"Eco Ping-Pong", "Ping-Pong Echo"},
        {"Saturador V\xC3\xA1lvula", "Tube Saturator"},
        {"Distorsi\xC3\xB3n Pedal", "Pedal Distortion"},
        {"Filtro Resonante", "Resonant Filter"},
        {"Chorus Ancho", "Wide Chorus"},
        {"Phaser Vintage", "Vintage Phaser"},
        {"Puerta de Ruido", "Noise Gate"},
        {"Multibanda Pro", "Multiband Pro"},
        {"Analizador Espectral", "Spectrum Analyzer"},
        {"Medidor LUFS", "LUFS Meter"},
        {"Afinador Vocal", "Vocal Tuner"},
        {"Doblador de Voz", "Voice Doubler"},
        {"Armonizador", "Harmonizer"},
        {"Sintetizador Anal\xC3\xB3gico", "Analog Synth"},
        {"Piano de Cola", "Grand Piano"},
        {"Ecualizador Gr\xC3\xA1"
         "fico",
         "Graphic EQ"},
        {"EQ Din\xC3\xA1mico", "Dynamic EQ"},
        {"Filtro Pasa Altos", "High-pass Filter"},
        {"Utilidad Ancho Est\xC3\xA9reo", "Stereo Width Utility"},
        {"Controlador de Ganancia", "Gain Controller"},
        {"Preamp Consola", "Console Preamp"},
        {"Cinta Estudio", "Studio Tape"},
        {"Bus Compresor", "Bus Compressor"},
        {"Pre-delay Tiempo", "Pre-delay Time"},
        {"Caja de Ritmos", "Drum Machine"},
        {"Reverb C\xC3\xA1mara", "Chamber Reverb"},
        {"Reverb Espacial", "Space Reverb"},
        {"Flanger Jet", "Jet Flanger"},
        {"Tr\xC3\xA9molo Pulsante", "Pulsing Tremolo"},
        {"Reverb Viejo", "Old Reverb"},
        {"Archivo Sonoro", "Sound Archive"},
        {"Br\xC3\xBAjula DSP", "Compass DSP"},
        {"Faro Plugins", "Lighthouse Plugins"},
        {"Granito Audio", "Granite Audio"},
        {"Horizonte FX", "Horizon FX"},
        {"Cobalto Labs", "Cobalt Labs"},
    };
    for (const auto& p : kEnglish)
        if (std::string_view(p.es) == es)
            return p.en;
    return es;
}

// formats: V = VST3, A = AU, C = CLAP. sc = canales del bus de sidechain (0 = sin bus).
struct Row
{
    const char* name;
    int vendor;
    const char* category;
    const char* formats;
    int sc;
    bool instrument;
};

constexpr Row kRows[] = {
    {"Ecualizador Paramétrico", 0, "Fx|EQ", "VAC", 0, false},
    {"Compresor Clásico", 0, "Fx|Dynamics", "VC", 2, false},
    {"Limitador Transparente", 0, "Fx|Dynamics", "V", 0, false},
    {"De-esser Suave", 0, "Fx|Dynamics", "V", 1, false},
    {"Reverb Sala", 1, "Fx|Reverb", "VA", 0, false},
    {"Reverb Plato", 1, "Fx|Reverb", "V", 0, false},
    {"Delay Cinta", 1, "Fx|Delay", "VC", 0, false},
    {"Eco Ping-Pong", 1, "Fx|Delay", "V", 0, false},
    {"Saturador Válvula", 2, "Fx|Distortion", "V", 0, false},
    {"Distorsión Pedal", 2, "audio-effect", "C", 0, false},
    {"Filtro Resonante", 2, "Fx|Filter", "C", 0, false},
    {"Chorus Ancho", 2, "Fx|Modulation", "V", 0, false},
    {"Phaser Vintage", 2, "Fx|Modulation", "A", 0, false},
    {"Puerta de Ruido", 3, "Fx|Dynamics", "V", 2, false},
    {"Multibanda Pro", 3, "Fx|Dynamics", "V", 2, false},
    {"Analizador Espectral", 3, "Fx|Analyzer", "V", 0, false},
    {"Medidor LUFS", 3, "Fx|Tools", "A", 0, false},
    {"Afinador Vocal", 4, "Fx|Pitch Shift", "V", 0, false},
    {"Doblador de Voz", 4, "Fx|Pitch Shift", "C", 0, false},
    {"Armonizador", 4, "Fx|Pitch Shift", "C", 0, false},
    {"Sintetizador Analógico", 4, "Instrument|Synth", "V", 0, true},
    {"Piano de Cola", 4, "Instrument|Piano", "A", 0, true},
    {"Ecualizador Gráfico", 5, "Fx|EQ", "V", 0, false},
    {"EQ Dinámico", 5, "Fx|EQ", "V", 2, false},
    {"Filtro Pasa Altos", 5, "Fx|Filter", "V", 0, false},
    {"Utilidad Ancho Estéreo", 5, "Fx|Tools", "C", 0, false},
    {"Controlador de Ganancia", 5, "Fx|Tools", "V", 0, false},
    {"Preamp Consola", 6, "Fx|Distortion", "V", 0, false},
    {"Cinta Estudio", 6, "Fx|Distortion", "A", 0, false},
    {"Bus Compresor", 6, "Fx|Dynamics", "V", 2, false},
    {"Pre-delay Tiempo", 6, "audio-effect", "C", 0, false},
    {"Caja de Ritmos", 6, "Instrument|Drums", "C", 0, true},
    {"Reverb Cámara", 7, "Fx|Reverb", "V", 0, false},
    {"Reverb Espacial", 7, "Fx|Reverb", "C", 0, false},
    {"Flanger Jet", 7, "Fx|Modulation", "V", 0, false},
    {"Trémolo Pulsante", 7, "Fx|Modulation", "A", 0, false},
    {"Vocoder", 7, "Fx|Modulation", "V", 1, false},
};

std::string slug(const std::string& name)
{
    std::string out;
    for (const char c : name)
        out += (std::isalnum(static_cast<unsigned char>(c)) != 0 && static_cast<unsigned char>(c) < 0x80) ? c : '-';
    return out;
}

// WS-048 (b): latencia de demostración a 48 kHz (muestras); -1 = el escáner no pudo medirla.
int mockLatency48k(const Row& row)
{
    const std::string name = row.name;
    const std::string category = row.category;
    if (name == "Medidor LUFS" || name == "Vocoder" || name == "Caja de Ritmos")
        return -1;
    if (name == "Limitador Transparente")
        return 96; // 2 ms de look-ahead
    if (name == "Multibanda Pro")
        return 192; // 4 ms
    if (name == "Reverb Espacial")
        return 480; // 10 ms
    if (name == "Reverb Cámara")
        return 144;
    if (name == "Afinador Vocal")
        return 2048;
    if (name == "Doblador de Voz")
        return 1024;
    if (name == "Armonizador")
        return 1536;
    if (name == "Ecualizador Gráfico")
        return 512; // fase lineal
    if (name == "EQ Dinámico")
        return 64;
    if (category.find("EQ") != std::string::npos)
        return 32;
    if (category.find("Distortion") != std::string::npos)
        return 48; // sobremuestreo
    return 0;
}

PluginDescription describe(const Row& row, char format, int serial)
{
    PluginDescription d;
    d.ref.name = sampleText(row.name);
    d.ref.vendor = sampleText(kVendors[row.vendor]);
    d.ref.version = "1." + std::to_string(serial % 7) + "." + std::to_string(serial % 3);
    d.category = row.category;
    d.numInputs = 2;
    d.numOutputs = 2;
    d.hasEditor = true;
    d.isInstrument = row.instrument;
    d.acceptsMidi = row.instrument;
    d.sidechainChannels = row.sc;
    d.latencySamples48k = mockLatency48k(row);
    d.latencyVariesWithBuffer =
        std::string(row.name) == "Ecualizador Gráfico" || std::string(row.name) == "Afinador Vocal";
    d.fileSize = 1'500'000 + 37'000 * serial;
    d.fileModifiedUnixMs = 1'760'000'000'000 + 86'400'000LL * serial;
    const auto vendorSlug = slug(kVendors[row.vendor]); // el uid no depende del idioma
    const auto nameSlug = slug(row.name);
    char uid[40];
    switch (format)
    {
    case 'V':
        d.ref.format = PluginFormatId::Vst3;
        std::snprintf(uid, sizeof uid, "5753%04X%04X%04X%04X%08X", serial, row.vendor, serial * 7, row.vendor * 3,
                      serial * 2654435u);
        d.ref.uid = uid;
        d.ref.path = "$VST3/" + vendorSlug + "/" + nameSlug + ".vst3";
        d.absolutePath = "C:/Program Files/Common Files/VST3/" + vendorSlug + "/" + nameSlug + ".vst3";
        break;
    case 'C':
        d.ref.format = PluginFormatId::Clap;
        d.ref.uid = "audio.backlinedsp.demo." + vendorSlug + "." + nameSlug;
        d.ref.path = "$CLAP/" + vendorSlug + "/" + nameSlug + ".clap";
        d.absolutePath = "C:/Program Files/Common Files/CLAP/" + vendorSlug + "/" + nameSlug + ".clap";
        break;
    default:
        d.ref.format = PluginFormatId::AudioUnit;
        std::snprintf(uid, sizeof uid, "%s:W%03d:Wsdm", row.instrument ? "aumu" : "aufx", serial);
        d.ref.uid = uid;
        d.absolutePath = "/Library/Audio/Plug-Ins/Components/" + nameSlug + ".component";
        break;
    }
    return d;
}

PluginDescription recoveredPlugin()
{
    PluginDescription d;
    d.ref.format = PluginFormatId::Vst3;
    d.ref.uid = "5753FFFF000000000000000000000001";
    d.ref.name = sampleText("Reverb Viejo");
    d.ref.vendor = sampleText("Archivo Sonoro");
    d.ref.version = "0.9.4";
    d.ref.path = "$VST3/Viejo/Reverb-Viejo.vst3";
    d.absolutePath = "$VST3/Viejo/Reverb-Viejo.vst3";
    d.category = "Fx|Reverb";
    d.numInputs = 2;
    d.numOutputs = 2;
    d.hasEditor = true;
    return d;
}
} // namespace

MockPluginLibrary::MockPluginLibrary()
{
    int serial = 1;
    for (const auto& row : kRows)
    {
        for (const char* f = row.formats; *f != '\0'; ++f)
            catalog_.push_back(describe(row, *f, serial++));
    }
    BlacklistEntry crashed{"$VST3/Viejo/Reverb-Viejo.vst3", "crashed", "2026-10-27T18:02:11Z"};
    BlacklistEntry timedOut{"$VST3/Raros/Sintetizador-Antiguo.vst3", "timedOut", "2026-10-27T18:03:40Z"};
    blacklist_ = {crashed, timedOut};
    recoverable_ = recoveredPlugin(); // el primero se recupera al reintentarlo; el segundo vuelve a fallar
    scanner_.lastSummary =
        ScanSummaryView{static_cast<int>(catalog_.size()), static_cast<int>(catalog_.size()), 2, false};
}

const PluginDescription* MockPluginLibrary::find(PluginFormatId format, const std::string& uid) const
{
    const auto it = std::find_if(catalog_.begin(), catalog_.end(), [&](const PluginDescription& p)
                                 { return p.ref.format == format && p.ref.uid == uid; });
    return it == catalog_.end() ? nullptr : &*it;
}

void MockPluginLibrary::addBlacklisted(BlacklistEntry entry)
{
    blacklist_.push_back(std::move(entry));
    notify();
}

CommandResult MockPluginLibrary::startScan(bool rescanAll)
{
    if (scanner_.running)
        return CommandResult::NoChange;
    rescanAll_ = rescanAll;
    accumulated_ = 0.0;
    scanner_.running = true;
    scanner_.filesDone = 0;
    scanner_.filesTotal = rescanAll ? kFilesFullScan : kFilesQuickScan;
    scanner_.currentFile.clear();
    notify();
    return CommandResult::Ok;
}

CommandResult MockPluginLibrary::cancelScan()
{
    if (!scanner_.running)
        return CommandResult::NoChange;
    finishScan(true);
    return CommandResult::Ok;
}

CommandResult MockPluginLibrary::unblacklist(const std::string& path)
{
    const auto it =
        std::find_if(blacklist_.begin(), blacklist_.end(), [&](const BlacklistEntry& e) { return e.path == path; });
    if (it == blacklist_.end())
        return CommandResult::NotFound;
    retryPaths_.push_back(it->path);
    blacklist_.erase(it);
    notify();
    return CommandResult::Ok;
}

void MockPluginLibrary::finishScan(bool cancelled)
{
    const int total = scanner_.filesTotal;
    scanner_.running = false;
    scanner_.currentFile.clear();
    if (!cancelled)
    {
        scanner_.filesDone = total;
        // Los archivos reintentados: el primero se recupera, el segundo vuelve a fallar.
        for (const auto& path : retryPaths_)
        {
            if (recoverable_.absolutePath == path)
                catalog_.push_back(recoverable_);
            else
                blacklist_.push_back({path, "timedOut", "2026-10-28T09:00:00Z"});
        }
        retryPaths_.clear();
    }
    const int found = static_cast<int>(catalog_.size());
    const int cache = cancelled ? 0 : (rescanAll_ ? 0 : std::max(0, found - 4));
    scanner_.lastSummary = ScanSummaryView{found, cache, static_cast<int>(blacklist_.size()), cancelled};
    notify();
}

bool MockPluginLibrary::advance(double seconds)
{
    if (!scanner_.running || seconds <= 0.0)
        return false;
    accumulated_ += seconds * kFilesPerSecond;
    const int done = std::min(scanner_.filesTotal, static_cast<int>(std::floor(accumulated_)));
    if (done >= scanner_.filesTotal)
    {
        finishScan(false);
        return true;
    }
    if (done == scanner_.filesDone)
        return false;
    scanner_.filesDone = done;
    const auto& d = catalog_[static_cast<std::size_t>(done) % catalog_.size()];
    scanner_.currentFile = d.absolutePath;
    notify();
    return true;
}
} // namespace backlinedsp::ui
