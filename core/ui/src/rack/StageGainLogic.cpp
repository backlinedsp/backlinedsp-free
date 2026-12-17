#include "backlinedsp/ui/rack/StageGainLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/DesignText.h"

#include <cctype>
#include <cmath>
#include <cstdlib>

namespace backlinedsp::ui
{
float snapStageDb(float db) noexcept
{
    const float c = clampStageDb(db);
    const float snapped = std::round(c * 10.0f) / 10.0f;
    return snapped == 0.0f ? 0.0f : snapped; // sin cero negativo
}

std::string formatStageGain(float db)
{
    const float v = snapStageDb(db);
    if (v == 0.0f)
        return formatNumberText(0.0, 1, false); // WS-327: «0,0» en es, «0.0» en en (el cero no lleva signo)
    return formatNumberText(static_cast<double>(v), 1, true);
}

std::string formatStageGainUnit(float db)
{
    return formatStageGain(db) + " dB";
}

std::optional<float> parseStageGainText(const std::string& text)
{
    std::string t;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        if (text.compare(i, 3, "\xE2\x88\x92") == 0) // «−» (signo menos)
        {
            t += '-';
            i += 3;
        }
        else if (c == ',')
        {
            t += '.';
            ++i;
        }
        else if (std::isspace(c) != 0)
        {
            t += ' ';
            ++i;
        }
        else
        {
            t += static_cast<char>(std::tolower(c));
            ++i;
        }
    }
    // Los espacios sólo valen alrededor de la cifra y antes de «dB»: «1 2» no es +12 (QA H1).
    const auto trim = [](std::string& v)
    {
        while (!v.empty() && v.back() == ' ')
            v.pop_back();
        v.erase(0, v.find_first_not_of(' '));
    };
    trim(t);
    if (t.size() >= 2 && t.compare(t.size() - 2, 2, "db") == 0)
        t.erase(t.size() - 2);
    trim(t);
    if (t.empty())
        return std::nullopt;
    std::size_t digits = 0, dots = 0;
    for (std::size_t i = 0; i < t.size(); ++i)
    {
        const char c = t[i];
        if (c >= '0' && c <= '9')
            ++digits;
        else if (c == '.')
            ++dots;
        else if (!((c == '-' || c == '+') && i == 0))
            return std::nullopt;
    }
    if (digits == 0 || dots > 1)
        return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || !std::isfinite(value))
        return std::nullopt;
    // Medio paso de tolerancia para que «12,04» no se rechace por redondeo, pero «12,1» sí.
    if (value < static_cast<double>(kStageMinDb) - 0.05 || value > static_cast<double>(kStageMaxDb) + 0.05)
        return std::nullopt;
    return snapStageDb(static_cast<float>(value));
}

std::string stageGainEntryHelp()
{
    return i18n::tr("app.plugin.stageGain.entryHelp");
}

bool stageGainsShown(const ChannelView& channel) noexcept
{
    return channel.stageGainsKnown;
}

CommandResult applyStageGain(IRackSource& source, ChannelId channel, StageGain which, float db)
{
    const float v = snapStageDb(db);
    (void)which; // WS-215: sólo queda StageGain::Input
    return source.setInputGainDb(channel, v);
}
} // namespace backlinedsp::ui
