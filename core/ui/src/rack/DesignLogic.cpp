#include "backlinedsp/ui/PluginFamily.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <vector>

namespace backlinedsp::ui
{
namespace
{
std::string lower(std::string_view s)
{
    std::string out(s);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string trim(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    return s.substr(i);
}

struct CategoryRule
{
    std::string_view token;
    PluginFamily family;
};

constexpr std::array<CategoryRule, 33> kCategoryRules = {{
    {"dynamics", PluginFamily::Dynamics},
    {"compressor", PluginFamily::Dynamics},
    {"limiter", PluginFamily::Dynamics},
    {"gate", PluginFamily::Dynamics},
    {"expander", PluginFamily::Dynamics},
    {"transient-shaper", PluginFamily::Dynamics},
    {"eq", PluginFamily::EqFilter},
    {"equalizer", PluginFamily::EqFilter},
    {"filter", PluginFamily::EqFilter},
    {"reverb", PluginFamily::Reverb},
    {"spatial", PluginFamily::Reverb},
    {"surround", PluginFamily::Reverb},
    {"delay", PluginFamily::DelayMod},
    {"modulation", PluginFamily::DelayMod},
    {"chorus", PluginFamily::DelayMod},
    {"flanger", PluginFamily::DelayMod},
    {"phaser", PluginFamily::DelayMod},
    {"tremolo", PluginFamily::DelayMod},
    {"distortion", PluginFamily::Saturation},
    {"pitch-shift", PluginFamily::Pitch},
    {"pitch-correction", PluginFamily::Pitch},
    {"pitch-shifter", PluginFamily::Pitch},
    {"analyzer", PluginFamily::Utility},
    {"tools", PluginFamily::Utility},
    {"restoration", PluginFamily::Utility},
    {"mastering", PluginFamily::Utility},
    {"utility", PluginFamily::Utility},
    {"mixing", PluginFamily::Utility},
    {"instrument", PluginFamily::Other},
    {"synth", PluginFamily::Other},
    {"sampler", PluginFamily::Other},
    {"drum-machine", PluginFamily::Other},
    {"note-effect", PluginFamily::Other},
}};

/// true si la categoría reconoce algún rasgo (aunque sea «Otros», como un instrumento).
bool familyFromCategory(std::string_view category, PluginFamily& out)
{
    std::string token;
    const auto flush = [&]() -> bool
    {
        std::string t = trim(token);
        token.clear();
        std::replace(t.begin(), t.end(), ' ', '-');
        for (const auto& rule : kCategoryRules)
            if (rule.token == t)
            {
                out = rule.family;
                return true;
            }
        return false;
    };
    for (const char c : category)
    {
        if (c == '|' || c == ';' || c == ',')
        {
            if (flush())
                return true;
        }
        else
            token.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return flush();
}

bool containsWord(const std::vector<std::string>& words, std::string_view w)
{
    return std::find(words.begin(), words.end(), w) != words.end();
}

bool containsText(std::string_view haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string_view::npos;
}

std::vector<std::string> splitWords(std::string_view s)
{
    std::vector<std::string> words;
    std::string cur;
    for (const char c : s)
    {
        if (std::isalnum(static_cast<unsigned char>(c)) || (static_cast<unsigned char>(c) & 0x80) != 0)
            cur.push_back(c);
        else if (!cur.empty())
        {
            words.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty())
        words.push_back(cur);
    return words;
}

PluginFamily familyFromName(std::string_view rawName)
{
    const std::string name = lower(rawName);
    const auto words = splitWords(name);
    if (containsText(name, "comp") || containsText(name, "limit") || containsWord(words, "gate") ||
        containsText(name, "de-ess") || containsText(name, "deess"))
        return PluginFamily::Dynamics;
    if (containsWord(words, "eq") || containsText(name, "filter"))
        return PluginFamily::EqFilter;
    if (containsText(name, "verb") || containsText(name, "room") || containsText(name, "hall"))
        return PluginFamily::Reverb;
    if (containsText(name, "delay") || containsText(name, "echo") || containsText(name, "chorus"))
        return PluginFamily::DelayMod;
    if (containsWord(words, "sat") || containsText(name, "saturat") || containsText(name, "drive") ||
        containsText(name, "tape"))
        return PluginFamily::Saturation;
    if (containsText(name, "tune") || containsText(name, "pitch"))
        return PluginFamily::Pitch;
    if (containsText(name, "meter") || containsWord(words, "gain") || containsText(name, "util"))
        return PluginFamily::Utility;
    return PluginFamily::Other;
}

bool isFormatToken(const std::string& tokenLower)
{
    std::string t;
    for (const char c : tokenLower)
        if (c != '(' && c != ')' && c != '[' && c != ']')
            t.push_back(c);
    return t == "vst3" || t == "vst" || t == "vst2" || t == "au" || t == "clap" || t == "x64" || t == "x86" ||
           t == "mono" || t == "stereo" || t == "64-bit" || t == "32-bit" || t == "aax";
}

bool isLetterStart(unsigned char c)
{
    return std::isalpha(c) != 0 || c >= 0xC0;
}

/// Primer punto de código UTF-8 de `s` desde `pos`, en mayúsculas (ASCII y Latin-1). Avanza `pos`.
std::string nextCodePointUpper(std::string_view s, std::size_t& pos)
{
    const auto c0 = static_cast<unsigned char>(s[pos]);
    std::size_t len = 1;
    if (c0 >= 0xF0)
        len = 4;
    else if (c0 >= 0xE0)
        len = 3;
    else if (c0 >= 0xC0)
        len = 2;
    len = std::min(len, s.size() - pos);
    std::string cp(s.substr(pos, len));
    pos += len;
    if (len == 1)
        cp[0] = static_cast<char>(std::toupper(c0));
    else if (len == 2 && static_cast<unsigned char>(cp[0]) == 0xC3)
    {
        const auto c1 = static_cast<unsigned char>(cp[1]);
        if (c1 >= 0xA0 && c1 <= 0xBE && c1 != 0xB7) // à..þ pasan a À..Þ
            cp[1] = static_cast<char>(c1 - 0x20);
    }
    return cp;
}

std::size_t firstLetterPos(const std::string& w)
{
    for (std::size_t i = 0; i < w.size(); ++i)
        if (isLetterStart(static_cast<unsigned char>(w[i])))
            return i;
    return 0;
}
} // namespace

PluginFamily pluginFamily(std::string_view category, std::string_view name) noexcept
{
    try
    {
        PluginFamily f = PluginFamily::Other;
        if (familyFromCategory(category, f))
            return f;
        return familyFromName(name);
    }
    catch (...)
    {
        return PluginFamily::Other;
    }
}

const char* familyName(PluginFamily f) noexcept
{
    switch (f)
    {
    case PluginFamily::Dynamics:
        return "Dinámica";
    case PluginFamily::EqFilter:
        return "EQ y filtro";
    case PluginFamily::Reverb:
        return "Reverb y espacio";
    case PluginFamily::DelayMod:
        return "Delay y modulación";
    case PluginFamily::Saturation:
        return "Saturación";
    case PluginFamily::Pitch:
        return "Tono";
    case PluginFamily::Utility:
        return "Utilidad y análisis";
    case PluginFamily::Other:
        return "Otros";
    }
    return "Otros";
}

std::string glyphText(std::string_view pluginName, std::string_view vendor)
{
    try
    {
        std::string name = trim(std::string(pluginName));
        const std::string v = trim(std::string(vendor));
        // Fabricante inicial: «FabFilter Pro-Q 4» con fabricante «FabFilter».
        if (!v.empty() && name.size() > v.size() && lower(name.substr(0, v.size())) == lower(v) &&
            !std::isalnum(static_cast<unsigned char>(name[v.size()])))
            name = trim(name.substr(v.size()));

        std::vector<std::string> kept;
        std::string cur;
        const auto flushToken = [&]
        {
            if (!cur.empty() && !isFormatToken(lower(cur)))
                kept.push_back(cur);
            cur.clear();
        };
        for (const char c : name)
        {
            if (std::isspace(static_cast<unsigned char>(c)))
                flushToken();
            else
                cur.push_back(c);
        }
        flushToken();

        // Palabras: el guion y el guion bajo separan; los números sueltos no cuentan.
        std::vector<std::string> words;
        for (const auto& token : kept)
        {
            std::string w;
            const auto flushWord = [&]
            {
                const bool hasLetter = std::any_of(w.begin(), w.end(), [](char ch)
                                                   { return isLetterStart(static_cast<unsigned char>(ch)); });
                if (hasLetter)
                    words.push_back(w);
                w.clear();
            };
            for (const char c : token)
            {
                if (c == '-' || c == '_' || c == '.' || c == '(' || c == ')' || c == '[' || c == ']')
                    flushWord();
                else
                    w.push_back(c);
            }
            flushWord();
        }
        if (words.empty())
            return "?";

        std::string out;
        if (words.size() >= 2)
        {
            for (std::size_t i = 0; i < 2; ++i)
            {
                std::size_t pos = firstLetterPos(words[i]);
                out += nextCodePointUpper(words[i], pos);
            }
        }
        else
        {
            std::size_t pos = firstLetterPos(words[0]);
            out += nextCodePointUpper(words[0], pos);
            while (pos < words[0].size() && !isLetterStart(static_cast<unsigned char>(words[0][pos])))
                ++pos;
            if (pos < words[0].size())
                out += nextCodePointUpper(words[0], pos);
        }
        return out;
    }
    catch (...)
    {
        return "?";
    }
}
} // namespace backlinedsp::ui
