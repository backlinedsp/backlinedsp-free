#include "backlinedsp/ui/rack/NoticeLogic.h"

#include <algorithm>
#include <string>

namespace backlinedsp::ui
{
namespace
{
constexpr std::string_view kEllipsis = "\xE2\x80\xA6"; // «…»

/// Bytes de un carácter UTF-8 a partir de su primer byte (1 si el byte no es válido).
std::size_t charLength(unsigned char lead) noexcept
{
    if (lead >= 0xF0)
        return 4;
    if (lead >= 0xE0)
        return 3;
    if (lead >= 0xC0)
        return 2;
    return 1;
}

std::vector<std::string> splitWords(std::string_view text)
{
    std::vector<std::string> words;
    std::string current;
    for (const char c : text)
    {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
        {
            if (!current.empty())
                words.push_back(std::move(current));
            current.clear();
        }
        else
            current.push_back(c);
    }
    if (!current.empty())
        words.push_back(std::move(current));
    return words;
}

/// Recorta `s` por el final hasta que `s` + «…» quepa en `widthPx`. Búsqueda binaria sobre el número de caracteres (no
/// uno a uno: con un texto de miles de caracteres mediría miles de veces cadenas enormes): unas log2(n) mediciones.
std::string curtail(const std::string& s, int widthPx, const NoticeTextMeasure& measure)
{
    // Fronteras de carácter UTF-8: bytes donde empieza uno.
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < s.size(); ++i)
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80)
            starts.push_back(i);
    const auto candidate = [&](std::size_t chars)
    {
        std::string head = s.substr(0, chars < starts.size() ? starts[chars] : s.size());
        while (!head.empty() && head.back() == ' ')
            head.pop_back();
        return head + std::string(kEllipsis);
    };
    std::size_t lo = 0, hi = starts.size(); // lo siempre cabe («…» solo); se busca el mayor que cabe
    while (lo < hi)
    {
        const std::size_t mid = lo + (hi - lo + 1) / 2;
        if (measure(candidate(mid)) <= widthPx)
            lo = mid;
        else
            hi = mid - 1;
    }
    return candidate(lo);
}

/// Primer tramo de `word` que cabe en `widthPx` (al menos un carácter).
std::string headThatFits(const std::string& word, int widthPx, const NoticeTextMeasure& measure)
{
    std::string head;
    std::size_t i = 0;
    while (i < word.size())
    {
        const std::size_t n = std::min(charLength(static_cast<unsigned char>(word[i])), word.size() - i);
        const std::string next = head + word.substr(i, n);
        if (!head.empty() && measure(next) > widthPx)
            break;
        head = next;
        i += n;
    }
    return head;
}
} // namespace

WrappedNotice wrapNoticeText(std::string_view text, int widthPx, int maxLines, const NoticeTextMeasure& measure)
{
    WrappedNotice out;
    widthPx = std::max(1, widthPx);
    maxLines = std::max(1, maxLines);
    auto words = splitWords(text);
    if (words.empty())
    {
        out.lines.emplace_back();
        return out;
    }

    std::size_t next = 0;
    std::string line;
    while (next < words.size())
    {
        if (static_cast<int>(out.lines.size()) == maxLines - 1)
        {
            // Última línea: todo lo que queda; si no cabe, se corta con «…».
            std::string rest = line;
            for (; next < words.size(); ++next)
                rest += (rest.empty() ? "" : " ") + words[next];
            if (measure(rest) <= widthPx)
                out.lines.push_back(std::move(rest));
            else
            {
                out.lines.push_back(curtail(std::move(rest), widthPx, measure));
                out.truncated = true;
            }
            return out;
        }
        const std::string& word = words[next];
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (measure(candidate) <= widthPx)
        {
            line = candidate;
            ++next;
            continue;
        }
        if (!line.empty())
        {
            out.lines.push_back(std::move(line));
            line.clear();
            continue; // la palabra empieza línea nueva
        }
        // Una palabra sola más ancha que la línea: se parte por caracteres.
        const std::string head = headThatFits(word, widthPx, measure);
        out.lines.push_back(head);
        words[next] = word.substr(head.size());
        if (words[next].empty())
            ++next;
    }
    if (!line.empty() || out.lines.empty())
        out.lines.push_back(std::move(line));
    return out;
}
} // namespace backlinedsp::ui
