#include "backlinedsp/ui/rack/SessionLogic.h"

#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <string_view>

namespace backlinedsp::ui
{
namespace
{

std::string lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool endsWith(const std::string& text, const std::string& suffix)
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// El motivo listo para la plantilla (que pone el punto final). WS-308 (X5): sólo el mensaje del MOTOR (dato) pierde su
/// punto final; un motivo del catálogo no se toca.
std::string reasonForTemplate(const SessionReason& reason)
{
    std::string text = reason.text;
    if (reason.fromCatalog)
        return text;
    while (!text.empty() && (text.back() == '.' || text.back() == ' '))
        text.pop_back();
    return text;
}

std::string_view view(const std::string& text) noexcept
{
    return std::string_view(text);
}

std::string showReason()
{
    return i18n::tr("app.shell.menuItem.reason.showLocked");
}

std::string noLinkReason()
{
    return i18n::tr("app.shell.menuItem.reason.noLink");
}
} // namespace

// ---- Rótulos --------------------------------------------------------------------------------------------------------

std::string sessionLabel(const std::string& name, bool dirty)
{
    const std::string shown = name.empty() ? i18n::tr("app.shell.session.untitled") : name;
    return dirty ? i18n::tr("app.shell.session.label.dirty", {{"name", view(shown)}}) : shown;
}

std::string sessionWindowTitle(const std::string& name, bool dirty, const std::string& product)
{
    const auto label = sessionLabel(name, dirty);
    const std::string shownProduct = product.empty() ? std::string("BacklineDSP") : product;
    return i18n::tr("app.shell.window.title", {{"session", view(label)}, {"product", view(shownProduct)}});
}

bool isSessionFilePath(const std::string& path)
{
    const auto text = lower(path);
    return endsWith(text, ".backline") || endsWith(text, ".wstage");
}

std::string sessionFileStem(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    auto name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0)
        name.erase(dot);
    return name;
}

std::string normalizeSessionSavePath(const std::string& path)
{
    if (path.empty())
        return {};
    std::string out = path;
    std::replace(out.begin(), out.end(), '\\', '/');
    const auto lowered = lower(out);
    if (endsWith(lowered, ".backline"))
        return out;
    if (endsWith(lowered, ".wstage"))
        out.erase(out.size() - std::string(".wstage").size());
    return out + ".backline";
}

// ---- Pedir una acción de sesión
// ---------------------------------------------------------------------------------------

SessionContext sessionContextOf(const RackState& state, bool connected)
{
    SessionContext c;
    c.connected = connected;
    c.showMode = state.showMode;
    c.dirty = state.sessionDirty;
    c.hasPath = !state.sessionPath.empty();
    c.readOnly = state.sessionReadOnly;
    c.recovered = state.sessionRecovered;
    c.name = displaySessionName(state.showName, state.sessionPath);
    c.recoveredOriginal = state.sessionRecoveredOriginal;
    return c;
}

SessionPlan planSessionRequest(const SessionRequest& request, const SessionContext& context)
{
    SessionPlan plan;
    if (!context.connected)
    {
        plan.step = SessionStep::Blocked;
        plan.reason = i18n::tr("app.shell.session.block.noLink");
        return plan;
    }
    switch (request.kind)
    {
    case SessionRequestKind::New:
    case SessionRequestKind::Open:
    case SessionRequestKind::OpenPath:
        if (!ShowModePolicy(context.showMode)
                 .isAllowed(request.kind == SessionRequestKind::New ? RackCommand::NewSession
                                                                    : RackCommand::OpenSession))
        {
            plan.step = SessionStep::Blocked;
            plan.reason = i18n::tr("app.shell.session.block.showOpen");
            return plan;
        }
        if (request.kind != SessionRequestKind::Open && context.dirty)
        {
            plan.step = SessionStep::Confirm;
            plan.view = describeUnsavedForSession(context, request.kind);
            return plan;
        }
        return plan; // Run
    case SessionRequestKind::Save:
    case SessionRequestKind::SaveAs:
        return plan; // el modo SHOW las permite
    case SessionRequestKind::Revert:
        if (!ShowModePolicy(context.showMode).isAllowed(RackCommand::RevertSession))
        {
            plan.step = SessionStep::Blocked;
            plan.reason = i18n::tr("app.shell.session.block.showRevert");
            return plan;
        }
        if (!context.recovered)
        {
            plan.step = SessionStep::Blocked;
            plan.reason = i18n::tr("app.shell.session.block.notRecovered");
            return plan;
        }
        plan.step = SessionStep::Confirm;
        plan.view = describeRevertConfirm(context);
        return plan;
    }
    return plan;
}

CloseView describeUnsavedForSession(const SessionContext& context, SessionRequestKind kind)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Warning;
    const bool creating = kind == SessionRequestKind::New;
    const auto nameView = std::string_view(context.name);
    if (context.name.empty())
        view.title =
            i18n::tr(creating ? "app.shell.session.ask.title.new.generic" : "app.shell.session.ask.title.open.generic");
    else
        view.title =
            i18n::tr(creating ? "app.shell.session.ask.title.new.named" : "app.shell.session.ask.title.open.named",
                     {{"name", nameView}});
    if (!context.hasPath)
        view.detail = i18n::tr("app.shell.session.ask.detail.noFile");
    else if (context.readOnly)
        view.detail = i18n::tr("app.shell.session.ask.detail.readOnly");
    else
        view.detail = i18n::tr("app.shell.session.ask.detail");
    view.choices = {{CloseAction::SaveAndQuit, i18n::tr("app.shell.session.ask.save"), "close.session-save"},
                    {CloseAction::DiscardAndQuit, i18n::tr("app.shell.session.ask.discard"), "close.session-discard"},
                    {CloseAction::Cancel, i18n::tr("app.shell.action.cancel"), {}}};
    view.focus = 0;
    return view;
}

CloseView describeRevertConfirm(const SessionContext& context)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Warning;
    view.title = i18n::tr("app.shell.session.revert.title");
    const bool saved = !context.recoveredOriginal.empty();
    const auto nameView = std::string_view(context.name);
    if (saved)
        view.detail = context.name.empty()
                          ? i18n::tr("app.shell.session.revert.detail.saved.generic")
                          : i18n::tr("app.shell.session.revert.detail.saved.named", {{"name", nameView}});
    else
        view.detail = context.name.empty()
                          ? i18n::tr("app.shell.session.revert.detail.unsaved.generic")
                          : i18n::tr("app.shell.session.revert.detail.unsaved.named", {{"name", nameView}});
    view.choices = {{CloseAction::DiscardAndQuit,
                     saved ? i18n::tr("app.shell.session.revert.confirm.saved")
                           : i18n::tr("app.shell.session.revert.confirm.discard"),
                     "close.revert"},
                    {CloseAction::Cancel, i18n::tr("app.shell.action.cancel"), {}}};
    view.focus = 1; // la opción segura
    return view;
}

CloseView describeRestartConfirm()
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Warning;
    view.title = i18n::tr("app.shell.session.restart.title");
    view.detail = i18n::tr("app.shell.session.restart.detail");
    view.choices = {{CloseAction::DiscardAndQuit, i18n::tr("app.shell.session.restart.confirm"), "close.restart"},
                    {CloseAction::Cancel, i18n::tr("app.shell.action.cancel"), {}}};
    view.focus = 1;
    return view;
}

// ---- Textos de lo que sí se avisa
// ---------------------------------------------------------------------------------------

std::string textOpenFailed(const std::string& path, const SessionReason& reason)
{
    const auto name = sessionFileStem(path);
    // El mensaje del motor pierde el punto final para cerrar la frase con el de la plantilla; el motivo del catálogo
    // no se toca (WS-308).
    const auto why = reasonForTemplate(reason);
    if (name.empty())
        return why.empty() ? i18n::tr("app.shell.session.fail.open.generic.default")
                           : i18n::tr("app.shell.session.fail.open.generic", {{"reason", view(why)}});
    return why.empty() ? i18n::tr("app.shell.session.fail.open.named.default", {{"name", view(name)}})
                       : i18n::tr("app.shell.session.fail.open.named", {{"name", view(name)}, {"reason", view(why)}});
}

std::string textSaveFailed(const std::string& name, const SessionReason& reason)
{
    const auto why = reasonForTemplate(reason);
    if (name.empty())
        return why.empty() ? i18n::tr("app.shell.session.fail.save.generic.default")
                           : i18n::tr("app.shell.session.fail.save.generic", {{"reason", view(why)}});
    return why.empty() ? i18n::tr("app.shell.session.fail.save.named.default", {{"name", view(name)}})
                       : i18n::tr("app.shell.session.fail.save.named", {{"name", view(name)}, {"reason", view(why)}});
}

std::string textSessionActionFailed(SessionRequestKind kind, const SessionReason& reason)
{
    const auto why = reasonForTemplate(reason);
    const std::initializer_list<i18n::Arg> args = {{"reason", view(why)}};
    switch (kind)
    {
    case SessionRequestKind::New:
        return why.empty() ? i18n::tr("app.shell.session.fail.newSession.default")
                           : i18n::tr("app.shell.session.fail.newSession", args);
    case SessionRequestKind::Revert:
        return why.empty() ? i18n::tr("app.shell.session.fail.revert.default")
                           : i18n::tr("app.shell.session.fail.revert", args);
    case SessionRequestKind::Open:
    case SessionRequestKind::OpenPath:
        return why.empty() ? i18n::tr("app.shell.session.fail.openSession.default")
                           : i18n::tr("app.shell.session.fail.openSession", args);
    case SessionRequestKind::Save:
    case SessionRequestKind::SaveAs:
        return why.empty() ? i18n::tr("app.shell.session.fail.saveSession.default")
                           : i18n::tr("app.shell.session.fail.saveSession", args);
    }
    return {};
}

std::string textExternalOpenBlockedByShow(const std::string& path)
{
    const auto name = sessionFileStem(path);
    return i18n::tr("app.shell.session.fail.externalShow", {{"name", view(name)}});
}

std::string textExternalOpenNotSession(const std::string& path)
{
    const auto name = sessionFileStem(path);
    return i18n::tr("app.shell.session.fail.externalNotSession", {{"name", view(name)}});
}

std::string textRecoveryKept()
{
    return i18n::tr("app.shell.session.fail.recoveryKept");
}

RecoveryNotice describeRecovery(const RackState& state, const std::string& clockText)
{
    RecoveryNotice notice;
    const bool saved = !state.sessionRecoveredOriginal.empty();
    const auto name = displaySessionName(state.showName, state.sessionPath); // WS-347
    // Una clave por forma: nombre o «la sesión anterior» x con o sin hora x sin SHOW / con SHOW (guardada o no).
    const auto key = [&]() -> std::string_view
    {
        const int show = !state.showMode ? 0 : (saved ? 1 : 2);
        static constexpr std::string_view kKeys[2][2][3] = {
            {{"app.shell.session.recovery.generic", "app.shell.session.recovery.generic.showSaved",
              "app.shell.session.recovery.generic.showUnsaved"},
             {"app.shell.session.recovery.generic.time", "app.shell.session.recovery.generic.time.showSaved",
              "app.shell.session.recovery.generic.time.showUnsaved"}},
            {{"app.shell.session.recovery.named", "app.shell.session.recovery.named.showSaved",
              "app.shell.session.recovery.named.showUnsaved"},
             {"app.shell.session.recovery.named.time", "app.shell.session.recovery.named.time.showSaved",
              "app.shell.session.recovery.named.time.showUnsaved"}}};
        return kKeys[name.empty() ? 0 : 1][clockText.empty() ? 0 : 1][show];
    }();
    // i18n-keys: app.shell.session.recovery.*
    notice.text = i18n::tr(key, {{"name", view(name)}, {"clock", view(clockText)}});
    notice.action = saved ? i18n::tr("app.shell.session.revert.confirm.saved")
                          : i18n::tr("app.shell.session.revert.confirm.discard");
    if (state.showMode)
        notice.actionEnabled = false;
    return notice;
}

// ---- Barra de menús
// --------------------------------------------------------------------------------------------------

std::string menuShowReason()
{
    return showReason();
}

namespace
{
std::string localizedKeyName(Key key, bool mac)
{
    switch (key)
    {
    case Key::Space:
        return i18n::tr("app.shell.key.space");
    case Key::Enter:
        return i18n::tr("app.shell.key.enter");
    case Key::Escape:
        return i18n::tr("app.shell.key.escape");
    case Key::Backspace:
        return i18n::tr("app.shell.key.backspace");
    case Key::Delete:
        return i18n::tr("app.shell.key.delete");
    case Key::Left:
        return i18n::tr("app.shell.key.left");
    case Key::Right:
        return i18n::tr("app.shell.key.right");
    case Key::Up:
        return i18n::tr("app.shell.key.up");
    case Key::Down:
        return i18n::tr("app.shell.key.down");
    case Key::PageUp:
        return i18n::tr("app.shell.key.pageUp");
    case Key::PageDown:
        return i18n::tr("app.shell.key.pageDown");
    case Key::Home:
        return i18n::tr("app.shell.key.home");
    case Key::End:
        return i18n::tr("app.shell.key.end");
    default:
        return keyChordLabel(KeyChord{key, false, false, false}, mac);
    }
}
} // namespace

std::string menuShortcutLabel(const KeyChord& chord, bool mac)
{
    if (!chord.valid())
        return {};
    const auto name = localizedKeyName(chord.key, mac);
    // Una plantilla por combinación de modificadores (principal, alt, mayús) y plataforma: «Ctrl+Mayús+{key}».
    static constexpr std::string_view kPc[8] = {"",
                                                "app.shell.chord.pc.p",
                                                "app.shell.chord.pc.a",
                                                "app.shell.chord.pc.pa",
                                                "app.shell.chord.pc.s",
                                                "app.shell.chord.pc.ps",
                                                "app.shell.chord.pc.as",
                                                "app.shell.chord.pc.pas"};
    static constexpr std::string_view kMac[8] = {"",
                                                 "app.shell.chord.mac.p",
                                                 "app.shell.chord.mac.a",
                                                 "app.shell.chord.mac.pa",
                                                 "app.shell.chord.mac.s",
                                                 "app.shell.chord.mac.ps",
                                                 "app.shell.chord.mac.as",
                                                 "app.shell.chord.mac.pas"};
    const int combo = (chord.primary ? 1 : 0) | (chord.alt ? 2 : 0) | (chord.shift ? 4 : 0);
    if (combo == 0)
        return name;
    // i18n-keys: app.shell.chord.*
    return i18n::tr(mac ? kMac[combo] : kPc[combo], {{"key", view(name)}});
}

namespace
{
std::int64_t floorDiv(std::int64_t a, std::int64_t b)
{
    auto q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

/// Días desde 1970-01-01 de una fecha civil (algoritmo de Howard Hinnant).
std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civilFromDays(std::int64_t z, std::int64_t& y, unsigned& m, unsigned& d)
{
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const auto doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
}

bool readDigits(const std::string& text, std::size_t pos, std::size_t count, int& out)
{
    if (pos + count > text.size())
        return false;
    int v = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const char c = text[pos + i];
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}
} // namespace

std::string recentSessionAgeLabel(const std::string& usedAtIso, const DateClock& clock)
{
    if (usedAtIso.empty() || !clock.valid())
        return {};
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (usedAtIso.size() < 19 || !readDigits(usedAtIso, 0, 4, y) || usedAtIso[4] != '-' ||
        !readDigits(usedAtIso, 5, 2, mo) || usedAtIso[7] != '-' || !readDigits(usedAtIso, 8, 2, d) ||
        (usedAtIso[10] != 'T' && usedAtIso[10] != ' ') || !readDigits(usedAtIso, 11, 2, h) || usedAtIso[13] != ':' ||
        !readDigits(usedAtIso, 14, 2, mi) || usedAtIso[16] != ':' || !readDigits(usedAtIso, 17, 2, s))
        return {};
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60)
        return {};
    const std::int64_t usedEpoch =
        daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 + mi * 60 + s;
    const auto usedDay = floorDiv(usedEpoch + clock.utcOffsetSeconds, 86400);
    const auto nowDay = floorDiv(clock.nowEpochSeconds + clock.utcOffsetSeconds, 86400);
    const auto diff = nowDay - usedDay;
    if (diff <= 0)
        return i18n::tr("app.shell.age.today");
    if (diff == 1)
        return i18n::tr("app.shell.age.yesterday");
    if (diff < 7)
    {
        const auto days = std::to_string(diff);
        return i18n::tr("app.shell.age.daysAgo", {{"days", view(days)}});
    }
    static constexpr std::string_view kMonths[] = {
        "app.shell.age.month.jan", "app.shell.age.month.feb", "app.shell.age.month.mar", "app.shell.age.month.apr",
        "app.shell.age.month.may", "app.shell.age.month.jun", "app.shell.age.month.jul", "app.shell.age.month.aug",
        "app.shell.age.month.sep", "app.shell.age.month.oct", "app.shell.age.month.nov", "app.shell.age.month.dec"};
    std::int64_t uy = 0, ny = 0;
    unsigned um = 0, ud = 0, nm = 0, nd = 0;
    civilFromDays(usedDay, uy, um, ud);
    civilFromDays(nowDay, ny, nm, nd);
    const auto day = std::to_string(ud);
    // i18n-keys: app.shell.age.month.*
    const auto month = i18n::tr(kMonths[um - 1]);
    if (uy == ny)
        return i18n::tr("app.shell.age.date", {{"day", view(day)}, {"month", view(month)}});
    const auto year = std::to_string(uy);
    return i18n::tr("app.shell.age.dateYear", {{"day", view(day)}, {"month", view(month)}, {"year", view(year)}});
}

int menuIndexForMnemonic(char letter, std::string_view letters) noexcept
{
    // Validación (WS-350, QA C2): exactamente 4 letras ASCII distintas (sin distinguir mayúsculas). Si el catálogo trae
    // otra cosa (clave ausente, marcador «⟦…⟧», repetidas, no ASCII), se usan las de respaldo «AVDY».
    constexpr std::string_view kFallback = "AVDY";
    const auto upper = [](char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); };
    bool valid = letters.size() == 4;
    for (std::size_t i = 0; valid && i < 4; ++i)
    {
        const char c = upper(letters[i]);
        valid = c >= 'A' && c <= 'Z';
        for (std::size_t k = 0; valid && k < i; ++k)
            valid = upper(letters[k]) != c;
    }
    if (!valid)
        letters = kFallback;
    const char wanted = upper(letter);
    for (std::size_t i = 0; i < 4; ++i)
        if (upper(letters[i]) == wanted)
            return static_cast<int>(i);
    return -1;
}

int menuIndexForMnemonic(char letter) noexcept
{
    // WS-350: las letras salen del idioma activo (catálogo `app.shell.menu.mnemonics`: «AVDY» en español, «FVAH» en
    // inglés), no de una tabla fija.
    try
    {
        return menuIndexForMnemonic(letter, i18n::tr("app.shell.menu.mnemonics"));
    }
    catch (...)
    {
        return menuIndexForMnemonic(letter, std::string_view{});
    }
}

namespace
{
std::string shortcutOf(const KeyMap& keys, KeyAction action, bool mac)
{
    for (const auto& binding : keys.bindings())
        if (binding.action == action)
            return menuShortcutLabel(binding.chord, mac);
    return {};
}

MenuItem entry(MenuCommand command, std::string label, std::string shortcut = {})
{
    MenuItem item;
    item.command = command;
    item.label = std::move(label);
    item.shortcut = std::move(shortcut);
    return item;
}

MenuItem separator()
{
    MenuItem item;
    item.separator = true;
    return item;
}

/// Atenúa la entrada con su motivo corto (a la derecha, donde iría el atajo).
MenuItem& disable(MenuItem& item, const std::string& reason)
{
    item.enabled = false;
    item.shortcut = reason;
    return item;
}
} // namespace

std::vector<MenuSpec> buildMenus(const RackState& state, bool connected, const KeyMap& keys, const MenuExtras& extras)
{
    const ShowModePolicy policy(state.showMode);
    const bool mac = extras.mac;
    const bool hasPath = !state.sessionPath.empty();

    // ---- Archivo
    MenuSpec file;
    file.title = i18n::tr("app.shell.menu.file");
    {
        auto newItem = entry(MenuCommand::NewSession, i18n::tr("app.shell.menuItem.file.new"),
                             shortcutOf(keys, KeyAction::NewSession, mac));
        auto openItem = entry(MenuCommand::OpenSession, i18n::tr("app.shell.menuItem.file.open"),
                              shortcutOf(keys, KeyAction::OpenSession, mac));
        MenuItem recent = entry(MenuCommand::None, i18n::tr("app.shell.menuItem.file.recent"), "▸");
        if (!connected)
        {
            disable(newItem, noLinkReason());
            disable(openItem, noLinkReason());
            disable(recent, noLinkReason());
        }
        else if (!policy.isAllowed(RackCommand::NewSession))
        {
            disable(newItem, showReason());
            disable(openItem, showReason());
            disable(recent, showReason());
        }
        else
        {
            recent.shortcut.clear();
            if (state.recentSessions.empty())
            {
                MenuItem none = entry(MenuCommand::None, i18n::tr("app.shell.menuItem.file.recentNone"));
                none.enabled = false;
                recent.children.push_back(std::move(none));
            }
            else
            {
                for (const auto& r : state.recentSessions)
                {
                    MenuItem item = entry(MenuCommand::OpenRecent, r.name.empty() ? sessionFileStem(r.path) : r.name);
                    item.argument = r.path;
                    if (!r.exists)
                        disable(item, i18n::tr("app.shell.menuItem.reason.missing"));
                    else
                        item.shortcut = recentSessionAgeLabel(r.usedAt, extras.clock); // vacío si no hay fecha
                    recent.children.push_back(std::move(item));
                }
                recent.children.push_back(separator());
                recent.children.push_back(
                    entry(MenuCommand::ClearRecent, i18n::tr("app.shell.menuItem.file.recentClear")));
            }
        }
        auto save = entry(MenuCommand::SaveSession, i18n::tr("app.shell.menuItem.file.save"),
                          shortcutOf(keys, KeyAction::SaveSession, mac));
        auto saveAs = entry(MenuCommand::SaveSessionAs, i18n::tr("app.shell.menuItem.file.saveAs"),
                            shortcutOf(keys, KeyAction::SaveSessionAs, mac));
        auto reveal = entry(MenuCommand::RevealSession, i18n::tr("app.shell.menuItem.file.reveal"));
        auto settings = entry(MenuCommand::OpenSettings, i18n::tr("app.shell.menuItem.file.settings"),
                              shortcutOf(keys, KeyAction::OpenSettings, mac));
        if (!connected)
        {
            disable(save, noLinkReason());
            disable(saveAs, noLinkReason());
            disable(settings, noLinkReason());
        }
        if (!hasPath)
            disable(reveal, i18n::tr("app.shell.menuItem.reason.unsaved"));
        if (extras.sessionBusy) // lo que ya está atenuado conserva su motivo (enlace, SHOW)
        {
            for (auto* item : {&newItem, &openItem, &recent, &save, &saveAs})
                if (item->enabled)
                    disable(*item, extras.sessionBusyReason);
        }
        // WS-321: «Exit» en Windows y «Quit BacklineDSP» en macOS (convención de cada sistema).
        // i18n-keys: app.shell.menuItem.file.quit.*
        const auto* quitKey = mac ? "app.shell.menuItem.file.quit.mac" : "app.shell.menuItem.file.quit.pc";
        file.items = {std::move(newItem),
                      std::move(openItem),
                      std::move(recent),
                      separator(),
                      std::move(save),
                      std::move(saveAs),
                      separator(),
                      std::move(reveal),
                      std::move(settings),
                      separator(),
                      entry(MenuCommand::Quit, i18n::tr(quitKey), mac ? std::string{} : std::string("Alt+F4"))};
    }

    // ---- Ver
    MenuSpec view;
    view.title = i18n::tr("app.shell.menu.view");
    {
        view.items = {
            entry(MenuCommand::ShowRack, i18n::tr("app.shell.mode.rack"), shortcutOf(keys, KeyAction::ShowRack, mac)),
            entry(MenuCommand::ShowChain, i18n::tr("app.shell.mode.chain"),
                  shortcutOf(keys, KeyAction::ShowChain, mac)),
            entry(MenuCommand::ShowCues, i18n::tr("app.shell.mode.cues"), shortcutOf(keys, KeyAction::ShowCues, mac)),
            entry(MenuCommand::ShowChannels, i18n::tr("app.shell.mode.channels"),
                  shortcutOf(keys, KeyAction::ShowChannels, mac)),
            entry(MenuCommand::ShowMapping, i18n::tr("app.shell.mode.mapping"),
                  shortcutOf(keys, KeyAction::ShowMapping, mac)),
            separator(),
            entry(MenuCommand::ShowPlugins, i18n::tr("app.shell.menuItem.view.plugins")),
            entry(MenuCommand::OpenPalette, i18n::tr("app.shell.menuItem.view.palette"),
                  shortcutOf(keys, KeyAction::OpenPalette, mac)),
            entry(MenuCommand::OpenLoadNotices, i18n::tr("app.shell.menuItem.view.loadNotices"))};
        if (!connected)
        {
            for (auto& item : view.items)
                if (!item.separator)
                    disable(item, noLinkReason());
        }
        else
        {
            for (auto& item : view.items)
                if (item.command == MenuCommand::ShowPlugins && !policy.isAllowed(RackCommand::AddPlugin))
                    disable(item, showReason());
                else if (item.command == MenuCommand::OpenLoadNotices && !extras.loadNotices)
                    disable(item, i18n::tr("app.shell.menuItem.reason.none"));
        }
    }

    // ---- Audio
    MenuSpec audio;
    audio.title = i18n::tr("app.shell.menu.audio");
    {
        auto device = entry(MenuCommand::ShowDevice, i18n::tr("app.shell.menuItem.audio.device"),
                            shortcutOf(keys, KeyAction::ShowIo, mac));
        auto panic = entry(MenuCommand::PanicToggle,
                           state.panic.on ? i18n::tr("app.shell.menuItem.audio.panicOff")
                                          : i18n::tr("app.shell.menuItem.audio.panicOn"),
                           shortcutOf(keys, KeyAction::Panic, mac));
        auto show = entry(MenuCommand::EnableShowMode, i18n::tr("app.shell.menuItem.audio.show"));
        show.checked = state.showMode;
        if (state.showMode)
            disable(show, i18n::tr("app.shell.menuItem.reason.showExit"));
        auto pair = entry(MenuCommand::PairTablet, i18n::tr("app.shell.menuItem.audio.pair"));
        auto restart = entry(MenuCommand::RestartEngine, i18n::tr("app.shell.menuItem.audio.restart"));
        if (extras.restartBlocked)
            disable(restart, state.showMode ? std::string(showReason()) : extras.restartBlockedShortReason);
        if (!connected)
        {
            for (auto* item : {&device, &panic, &show, &pair, &restart})
                disable(*item, noLinkReason());
        }
        audio.items = {std::move(device), separator(), std::move(panic),  std::move(show),
                       std::move(pair),   separator(), std::move(restart)};
    }

    // ---- Ayuda
    MenuSpec help;
    help.title = i18n::tr("app.shell.menu.help");
    {
        auto helpMode = entry(MenuCommand::HelpMode, i18n::tr("app.shell.menuItem.help.mode"));
        helpMode.checked = extras.helpMode;
        auto report = entry(MenuCommand::SaveDiagnostics, i18n::tr("app.shell.menuItem.help.report"));
        auto notices = entry(MenuCommand::OpenNotices, i18n::tr("app.shell.menuItem.help.notices"));
        auto versions = entry(MenuCommand::ShowVersions, i18n::tr("app.shell.menuItem.help.versions"));
        if (!extras.noticesAvailable)
            disable(notices, i18n::tr("app.shell.menuItem.reason.noFile"));
        if (extras.dialogOpen && report.enabled)
            disable(report, i18n::tr("app.shell.menuItem.reason.dialog"));
        if (!connected)
        {
            disable(helpMode, noLinkReason());
            disable(report, noLinkReason());
            disable(versions, noLinkReason());
        }
        help.items = {std::move(helpMode), std::move(report), std::move(notices), std::move(versions)};
    }

    // ---- WS-353 (d): entradas aportadas por extensiones, al final de su menú (sin separador, como en la maqueta)
    std::vector<MenuSpec> menus{std::move(file), std::move(view), std::move(audio), std::move(help)};
    for (const auto& contributed : extras.extensionEntries)
    {
        if (contributed.menu < 0 || contributed.menu >= static_cast<int>(menus.size()))
            continue;
        auto item = entry(MenuCommand::Extension, contributed.title);
        item.argument = contributed.id;
        item.shortcut = contributed.badge;
        // Mismo criterio que la paleta, también con la extensión bloqueada: sin enlace o con SHOW, atenuada con motivo.
        if (contributed.needsLink && !connected)
            disable(item, noLinkReason());
        else if (!contributed.allowedInShow && state.showMode)
            disable(item, showReason());
        else if (contributed.locked)
            item.dimmed = true; // atenuada pero elegible: al elegirla explica el bloqueo, como la paleta
        menus[static_cast<std::size_t>(contributed.menu)].items.push_back(std::move(item));
    }
    return menus;
}
} // namespace backlinedsp::ui
