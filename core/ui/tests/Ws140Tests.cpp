// WS-140: formato único de números y convención «Ent/Sal». Lógica pura (sin JUCE). Nombres de TEST_CASE sólo ASCII.
//
// CA2: los mismos valores dan el mismo texto en cada superficie que enseña una ganancia: medidores/fader del Rack
// (`formatDb`), Cadena (`gainText`), Canales (`trimText`) y el formateador único (`formatDbUnitText`, el que usan
// Directo —BigFader—, los chips de Cues y el modelo del Rack). Cues y Rack se comprueban además en
// Ws081*/SnapshotTests.

#include "backlinedsp/ui/DesignText.h"
#include "backlinedsp/ui/MeterScale.h"
#include "backlinedsp/ui/rack/ChainLogic.h"
#include "backlinedsp/ui/rack/ChannelsLogic.h"
#include "backlinedsp/ui/rack/IoLogic.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"
#include "backlinedsp/ui/rack/StripLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <functional>
#include <regex>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
#define MINUS "\xe2\x88\x92"
#define INF_TEXT "\xe2\x88\x92\xe2\x88\x9e"

struct DbCase
{
    double db;
    const char* text;
};

const std::vector<DbCase> kDbCases = {
    {-3.04, MINUS "3,0 dB"}, {-0.04, "+0,0 dB"}, {0.0, "+0,0 dB"},          {0.04, "+0,0 dB"},
    {-80.0, INF_TEXT " dB"}, {2.5, "+2,5 dB"},   {-12.26, MINUS "12,3 dB"},
};
} // namespace

TEST_CASE("ws140 text: the same dB value gives the same text on every surface", "[ws140][text]")
{
    for (const auto& c : kDbCases)
    {
        INFO("db = " << c.db);
        CHECK(formatDbUnitText(c.db) == c.text);
        CHECK(formatDb(static_cast<float>(c.db)) == c.text);
        CHECK(gainText(static_cast<float>(c.db)) == c.text);
        CHECK(trimText(static_cast<float>(c.db)) == c.text);
    }
}

TEST_CASE("ws140 text: Hz, ms and percent share the decimal comma and the typographic minus", "[ws140][text]")
{
    CHECK(formatHzText(3100.0) == "3,10 kHz");
    CHECK(formatHzText(112.0) == "112 Hz");
    CHECK(formatMsValueText(2.7) == "2,7 ms");
    CHECK(formatMsValueText(-0.04) == "0,0 ms");
    CHECK(formatPercentText(0.5) == "50 %");
    CHECK(formatNumberText(-3.0, 0, true) == MINUS "3");
    CHECK(formatNumberText(5.0, 0, true) == "+5");
    CHECK(latencyEstimateText(1.26f) == "1,3 ms (estimada)");
    CHECK(latencyReportedText(0.04f) == "0,0 ms (motor)");
}

TEST_CASE("ws140 text: trimmed numbers and delegating formatters", "[ws140][text]")
{
    CHECK(formatNumberTrimText(48.0) == "48");
    CHECK(formatNumberTrimText(44.1) == "44,1");
    CHECK(formatNumberTrimText(-0.04) == "0");
    CHECK(formatNumberTrimText(-0.5) == MINUS "0,5");
    CHECK(formatSampleRateText(44100.0) == "44,1 kHz");
    CHECK(formatSampleRateText(48000.0) == "48 kHz");
    // Política de latencias: siempre un decimal.
    CHECK(formatMs(4.96) == "5,0 ms");
    CHECK(formatMs(0.0) == "0,0 ms");
    CHECK(formatMs(2.0) == "2,0 ms");
    CHECK(formatMs(0.7) == "0,7 ms");
    CHECK(formatMs(120.4) == "120,4 ms");
    CHECK(formatMs(-1.0) == "?");
    CHECK(bufferText(64, 48000.0) == "64 muestras (1,3 ms)");
    CHECK(latencyMsText(2.0f) == "2,0 ms");
    // Hz: el borde 999,7 redondea a 1000 y pasa a kHz.
    CHECK(formatHzText(999.4) == "999 Hz");
    CHECK(formatHzText(999.7) == "1,00 kHz");
    CHECK(formatHzText(1000.0) == "1,00 kHz");
    CHECK(latencyMsText(5.3f) == "5,3 ms");
    CHECK(sampleRateText(44100.0) == "44,1 kHz");
}

TEST_CASE("ws140 text: Ent and Sal are used by the strip caption and the Channels summary", "[ws140][text]")
{
    ChannelView c;
    c.in = {1};
    CHECK(sourceCaption(c) == "Ent 1");
    c.in = {1, 2};
    CHECK(sourceCaption(c) == "Ent 1-2");
    c.in = {1, 3};
    CHECK(sourceCaption(c) == "Ent 1, 3");
    c.in = {1};
    c.out = {1};
    CHECK(patchSummaryText(c) == "Ent 1 \xC2\xB7 Sal 1");
    CHECK(sourceCaption(c).rfind("In ", 0) == std::string::npos);
}

// CA1: ningún fuente de core/ui da formato a un dB, Hz, kHz o ms con printf fuera de DesignText.h. Las líneas que
// simulan texto de plugin (MockEngine) llevan la marca «WS-140: excluido».
TEST_CASE("ws140 source: no printf-style unit formatting outside DesignText", "[ws140][source]")
{
#ifdef BACKLINEDSP_UI_SOURCES_DIR
    namespace fs = std::filesystem;
    const std::regex pattern(R"(%[-+ 0-9.*]*f\s*(dB|ms|Hz|kHz))");
    int scanned = 0;
    std::vector<std::string> offenders;
    for (const char* sub : {"src", "include"})
        for (const auto& entry : fs::recursive_directory_iterator(fs::path(BACKLINEDSP_UI_SOURCES_DIR) / sub))
        {
            if (!entry.is_regular_file() || entry.path().filename() == "DesignText.h")
                continue;
            const auto ext = entry.path().extension().string();
            if (ext != ".cpp" && ext != ".h")
                continue;
            ++scanned;
            std::ifstream in(entry.path());
            std::vector<std::string> lines;
            for (std::string line; std::getline(in, line);)
                lines.push_back(line);
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                // La marca puede ir en la misma línea o en la siguiente (clang-format parte las llamadas largas).
                const auto marked = [&](std::size_t k)
                { return k < lines.size() && lines[k].find("WS-140: excluido") != std::string::npos; };
                if (std::regex_search(lines[i], pattern) && !marked(i) && !marked(i + 1))
                    offenders.push_back(entry.path().filename().string() + ":" + std::to_string(i + 1));
            }
        }
    CHECK(scanned > 50);
    for (const auto& o : offenders)
        FAIL_CHECK("formateo con printf fuera de DesignText.h: " << o);
    CHECK(offenders.empty());
#else
    SUCCEED("sin BACKLINEDSP_UI_SOURCES_DIR");
#endif
}
