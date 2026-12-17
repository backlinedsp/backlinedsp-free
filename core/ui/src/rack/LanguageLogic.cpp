#include "backlinedsp/ui/rack/LanguageLogic.h"

#include "backlinedsp/i18n/I18n.h"

#include <algorithm>

namespace backlinedsp::ui
{
namespace
{
constexpr std::string_view kPseudoLanguage = "qps-ploc";

/// Español, luego inglés y el resto por código.
int rankOf(std::string_view code)
{
    if (code == "es")
        return 0;
    if (code == "en")
        return 1;
    return 2;
}
} // namespace

std::vector<LanguageOption> languageOptions(std::string_view activeCode)
{
    std::vector<LanguageOption> out;
    for (const auto& language : i18n::available())
    {
        if (language.code == kPseudoLanguage)
            continue;
        out.push_back({language.code, language.nativeName, language.code == activeCode});
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const LanguageOption& a, const LanguageOption& b)
                     {
                         if (rankOf(a.code) != rankOf(b.code))
                             return rankOf(a.code) < rankOf(b.code);
                         return a.code < b.code;
                     });
    return out;
}

LanguageConfirmView describeLanguageConfirm(std::string_view targetName)
{
    // Las tres claves llevan el mismo texto bilingüe en todos los catálogos (a propósito): no dependen del idioma
    // activo.
    LanguageConfirmView view;
    view.text = i18n::tr("app.settings.language.confirm.text", {{"language", targetName}});
    view.confirmLabel = i18n::tr("app.settings.language.confirm.ok");
    view.cancelLabel = i18n::tr("app.settings.language.confirm.cancel");
    return view;
}

bool LanguageChoice::choose(std::string_view activeCode, std::string_view code)
{
    if (code.empty() || code == activeCode)
    {
        pending_.reset();
        return false;
    }
    pending_ = std::string(code);
    return true;
}

std::optional<std::string> LanguageChoice::confirm()
{
    auto out = std::move(pending_);
    pending_.reset();
    return out;
}
} // namespace backlinedsp::ui
