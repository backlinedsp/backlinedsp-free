#include "backlinedsp/ui/rack/SessionLogic.h"

#include "backlinedsp/ui/rack/ShowModePolicy.h"

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace backlinedsp::ui
{
namespace
{
const char* const kShowReason = "bloqueado en SHOW";
const char* const kNoLinkReason = "sin enlace";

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

/// Quita el punto final para poder cerrar la frase con el nuestro.
std::string withoutFinalDot(std::string text)
{
    while (!text.empty() && (text.back() == '.' || text.back() == ' '))
        text.pop_back();
    return text;
}

std::string quoted(const std::string& name)
{
    return "«" + name + "»";
}

std::string nameOrGeneric(const std::string& name)
{
    return name.empty() ? "la sesión" : quoted(name);
}
} // namespace

// ---- Rótulos --------------------------------------------------------------------------------------------------------

std::string sessionLabel(const std::string& name, bool dirty)
{
    const std::string shown = name.empty() ? "Sin título" : name;
    return dirty ? shown + " ●" : shown;
}

std::string sessionWindowTitle(const std::string& name, bool dirty, const std::string& product)
{
    return sessionLabel(name, dirty) + " — " + (product.empty() ? std::string("BacklineDSP") : product);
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
    c.name = state.showName;
    c.recoveredOriginal = state.sessionRecoveredOriginal;
    return c;
}

SessionPlan planSessionRequest(const SessionRequest& request, const SessionContext& context)
{
    SessionPlan plan;
    if (!context.connected)
    {
        plan.step = SessionStep::Blocked;
        plan.reason = "Sin enlace con el motor: ahora no se pueden abrir, crear ni guardar sesiones.";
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
            plan.reason = "El modo SHOW está activo: sal de él para abrir o crear otra sesión.";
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
            plan.reason = "El modo SHOW está activo: sal de él para volver a la versión guardada.";
            return plan;
        }
        if (!context.recovered)
        {
            plan.step = SessionStep::Blocked;
            plan.reason = "Esta sesión no viene de un autoguardado: no hay nada que descartar.";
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
    const std::string what = kind == SessionRequestKind::New ? "crear una sesión nueva" : "abrir otra sesión";
    view.title = "¿Guardar los cambios de " + nameOrGeneric(context.name) + " antes de " + what + "?";
    view.detail = "Si no los guardas, se pierden.";
    if (!context.hasPath)
        view.detail += " Aún no tiene archivo: te pedirá el nombre y la carpeta.";
    else if (context.readOnly)
        view.detail += " Es de una versión más nueva: se guardará con otro nombre.";
    view.choices = {{CloseAction::SaveAndQuit, "Guardar", "close.session-save"},
                    {CloseAction::DiscardAndQuit, "No guardar", "close.session-discard"},
                    {CloseAction::Cancel, "Cancelar", {}}};
    view.focus = 0;
    return view;
}

CloseView describeRevertConfirm(const SessionContext& context)
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Warning;
    view.title = "¿Volver a la versión guardada?";
    const bool saved = !context.recoveredOriginal.empty();
    if (saved)
        view.detail = "Se descartan los cambios recuperados de " + nameOrGeneric(context.name) +
                      " y se abre el archivo guardado. No se puede deshacer.";
    else
        view.detail = nameOrGeneric(context.name) +
                      " no se llegó a guardar: se descartan los cambios recuperados y queda una sesión vacía. No se "
                      "puede deshacer.";
    view.choices = {{CloseAction::DiscardAndQuit, saved ? "Volver a la versión guardada" : "Descartar lo recuperado",
                     "close.revert"},
                    {CloseAction::Cancel, "Cancelar", {}}};
    view.focus = 1; // la opción segura
    return view;
}

CloseView describeRestartConfirm()
{
    CloseView view;
    view.confirm = true;
    view.kind = NoticeKind::Warning;
    view.title = "¿Reiniciar el motor?";
    view.detail = "El audio se corta unos segundos mientras el motor se reinicia. Los cambios sin guardar se guardan "
                  "antes.";
    view.choices = {{CloseAction::DiscardAndQuit, "Reiniciar el motor", "close.restart"},
                    {CloseAction::Cancel, "Cancelar", {}}};
    view.focus = 1;
    return view;
}

// ---- Textos de lo que sí se avisa
// ---------------------------------------------------------------------------------------

std::string textOpenFailed(const std::string& path, const std::string& reason)
{
    const auto name = sessionFileStem(path);
    const auto why = withoutFinalDot(reason);
    return "No se pudo abrir " + (name.empty() ? std::string("la sesión") : quoted(name)) + ": " +
           (why.empty() ? std::string("el archivo no se pudo leer") : why) + ".";
}

std::string textSaveFailed(const std::string& name, const std::string& reason)
{
    const auto why = withoutFinalDot(reason);
    return "No se pudo guardar " + nameOrGeneric(name) + ": " +
           (why.empty() ? std::string("el motor no pudo escribir el archivo") : why) + ".";
}

std::string textSessionActionFailed(SessionRequestKind kind, const std::string& reason)
{
    const auto why = withoutFinalDot(reason);
    const std::string tail = ": " + (why.empty() ? std::string("el motor no lo hizo") : why) + ".";
    switch (kind)
    {
    case SessionRequestKind::New:
        return "No se pudo crear una sesión nueva" + tail;
    case SessionRequestKind::Revert:
        return "No se pudo volver a la versión guardada" + tail;
    case SessionRequestKind::Open:
    case SessionRequestKind::OpenPath:
        return "No se pudo abrir la sesión" + tail;
    case SessionRequestKind::Save:
    case SessionRequestKind::SaveAs:
        return "No se pudo guardar la sesión" + tail;
    }
    return {};
}

std::string textExternalOpenBlockedByShow(const std::string& path)
{
    return "No se abrió " + quoted(sessionFileStem(path)) +
           ": el modo SHOW está activo. Sal de él para abrir otra sesión.";
}

std::string textExternalOpenNotSession(const std::string& path)
{
    return "No se abrió " + quoted(sessionFileStem(path)) + ": no es una sesión de BacklineDSP (.backline o .wstage).";
}

std::string textRecoveryKept()
{
    return "No se pudo apartar un autoguardado de la sesión anterior; se conserva en la carpeta de datos.";
}

RecoveryNotice describeRecovery(const RackState& state, const std::string& clockText)
{
    RecoveryNotice notice;
    const bool saved = !state.sessionRecoveredOriginal.empty();
    const auto name = state.showName.empty() ? std::string{} : state.showName;
    notice.text = "Se han recuperado los cambios sin guardar de " +
                  (name.empty() ? std::string("la sesión anterior") : quoted(name));
    if (!clockText.empty())
        notice.text += " (de las " + clockText + ")";
    notice.text += ".";
    notice.action = saved ? "Volver a la versión guardada" : "Descartar lo recuperado";
    if (state.showMode)
    {
        notice.actionEnabled = false;
        notice.text +=
            saved ? " Sal del modo SHOW para volver a la versión guardada." : " Sal del modo SHOW para descartarlos.";
    }
    return notice;
}

// ---- Barra de menús
// --------------------------------------------------------------------------------------------------

const char* menuShowReason() noexcept
{
    return kShowReason;
}

namespace
{
std::string spanishKeyName(Key key, bool mac)
{
    switch (key)
    {
    case Key::Space:
        return "Espacio";
    case Key::Enter:
        return "Intro";
    case Key::Escape:
        return "Esc";
    case Key::Backspace:
        return "Retroceso";
    case Key::Delete:
        return "Supr";
    case Key::Left:
        return "Izquierda";
    case Key::Right:
        return "Derecha";
    case Key::Up:
        return "Arriba";
    case Key::Down:
        return "Abajo";
    case Key::PageUp:
        return "RePág";
    case Key::PageDown:
        return "AvPág";
    case Key::Home:
        return "Inicio";
    case Key::End:
        return "Fin";
    default:
        return keyChordLabel(KeyChord{key, false, false, false}, mac);
    }
}
} // namespace

std::string menuShortcutLabel(const KeyChord& chord, bool mac)
{
    if (!chord.valid())
        return {};
    std::string out;
    if (chord.primary)
        out += mac ? "Cmd+" : "Ctrl+";
    if (chord.alt)
        out += mac ? "Opción+" : "Alt+";
    if (chord.shift)
        out += "Mayús+";
    return out + spanishKeyName(chord.key, mac);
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
        return "hoy";
    if (diff == 1)
        return "ayer";
    if (diff < 7)
        return "hace " + std::to_string(diff) + " días";
    static const char* const kMonths[] = {"ene", "feb", "mar", "abr", "may", "jun",
                                          "jul", "ago", "sep", "oct", "nov", "dic"};
    std::int64_t uy = 0, ny = 0;
    unsigned um = 0, ud = 0, nm = 0, nd = 0;
    civilFromDays(usedDay, uy, um, ud);
    civilFromDays(nowDay, ny, nm, nd);
    auto text = std::to_string(ud) + " " + kMonths[um - 1];
    if (uy != ny)
        text += " " + std::to_string(uy);
    return text;
}

int menuIndexForMnemonic(char letter) noexcept
{
    switch (letter)
    {
    case 'A':
        return 0; // Archivo
    case 'V':
        return 1; // Ver
    case 'D':
        return 2; // Audio (Au«d»io)
    case 'Y':
        return 3; // Ayuda (A«y»uda)
    default:
        return -1;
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
    file.title = "Archivo";
    {
        auto newItem = entry(MenuCommand::NewSession, "Nueva sesión", shortcutOf(keys, KeyAction::NewSession, mac));
        auto openItem = entry(MenuCommand::OpenSession, "Abrir…", shortcutOf(keys, KeyAction::OpenSession, mac));
        MenuItem recent = entry(MenuCommand::None, "Abrir reciente", "▸");
        if (!connected)
        {
            disable(newItem, kNoLinkReason);
            disable(openItem, kNoLinkReason);
            disable(recent, kNoLinkReason);
        }
        else if (!policy.isAllowed(RackCommand::NewSession))
        {
            disable(newItem, kShowReason);
            disable(openItem, kShowReason);
            disable(recent, kShowReason);
        }
        else
        {
            recent.shortcut.clear();
            if (state.recentSessions.empty())
            {
                MenuItem none = entry(MenuCommand::None, "Sin sesiones recientes");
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
                        disable(item, "no se encuentra");
                    else
                        item.shortcut = recentSessionAgeLabel(r.usedAt, extras.clock); // vacío si no hay fecha
                    recent.children.push_back(std::move(item));
                }
                recent.children.push_back(separator());
                recent.children.push_back(entry(MenuCommand::ClearRecent, "Vaciar la lista"));
            }
        }
        auto save = entry(MenuCommand::SaveSession, "Guardar", shortcutOf(keys, KeyAction::SaveSession, mac));
        auto saveAs =
            entry(MenuCommand::SaveSessionAs, "Guardar como…", shortcutOf(keys, KeyAction::SaveSessionAs, mac));
        auto reveal = entry(MenuCommand::RevealSession, "Mostrar en el explorador");
        auto settings = entry(MenuCommand::OpenSettings, "Ajustes…", shortcutOf(keys, KeyAction::OpenSettings, mac));
        if (!connected)
        {
            disable(save, kNoLinkReason);
            disable(saveAs, kNoLinkReason);
            disable(settings, kNoLinkReason);
        }
        if (!hasPath)
            disable(reveal, "aún sin guardar");
        if (extras.sessionBusy) // lo que ya está atenuado conserva su motivo (enlace, SHOW)
        {
            for (auto* item : {&newItem, &openItem, &recent, &save, &saveAs})
                if (item->enabled)
                    disable(*item, extras.sessionBusyReason);
        }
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
                      entry(MenuCommand::Quit, "Salir", mac ? std::string{} : std::string("Alt+F4"))};
    }

    // ---- Ver
    MenuSpec view;
    view.title = "Ver";
    {
        view.items = {
            entry(MenuCommand::ShowRack, "Rack", shortcutOf(keys, KeyAction::ShowRack, mac)),
            entry(MenuCommand::ShowChain, "Cadena", shortcutOf(keys, KeyAction::ShowChain, mac)),
            entry(MenuCommand::ShowCues, "Cues", shortcutOf(keys, KeyAction::ShowCues, mac)),
            entry(MenuCommand::ShowChannels, "Canales", shortcutOf(keys, KeyAction::ShowChannels, mac)),
            entry(MenuCommand::ShowMapping, "Mapping", shortcutOf(keys, KeyAction::ShowMapping, mac)),
            separator(),
            entry(MenuCommand::ShowPlugins, "Biblioteca de plugins"),
            entry(MenuCommand::OpenPalette, "Paleta de órdenes", shortcutOf(keys, KeyAction::OpenPalette, mac)),
            entry(MenuCommand::OpenLoadNotices, "Avisos de carga…")};
        if (!connected)
        {
            for (auto& item : view.items)
                if (!item.separator)
                    disable(item, kNoLinkReason);
        }
        else
        {
            for (auto& item : view.items)
                if (item.command == MenuCommand::ShowPlugins && !policy.isAllowed(RackCommand::AddPlugin))
                    disable(item, kShowReason);
                else if (item.command == MenuCommand::OpenLoadNotices && !extras.loadNotices)
                    disable(item, "ninguno");
        }
    }

    // ---- Audio
    MenuSpec audio;
    audio.title = "Audio";
    {
        auto device = entry(MenuCommand::ShowDevice, "Dispositivo…", shortcutOf(keys, KeyAction::ShowIo, mac));
        auto panic = entry(MenuCommand::PanicToggle, state.panic.on ? "Desactivar pánico" : "Activar pánico",
                           shortcutOf(keys, KeyAction::Panic, mac));
        auto show = entry(MenuCommand::EnableShowMode, "Modo SHOW");
        show.checked = state.showMode;
        if (state.showMode)
            disable(show, "mantén pulsado SHOW para salir");
        auto pair = entry(MenuCommand::PairTablet, "Emparejar una tablet…");
        auto restart = entry(MenuCommand::RestartEngine, "Reiniciar el motor…");
        if (extras.restartBlocked)
            disable(restart, state.showMode ? std::string(kShowReason) : extras.restartBlockedShortReason);
        if (!connected)
        {
            for (auto* item : {&device, &panic, &show, &pair, &restart})
                disable(*item, kNoLinkReason);
        }
        audio.items = {std::move(device), separator(), std::move(panic),  std::move(show),
                       std::move(pair),   separator(), std::move(restart)};
    }

    // ---- Ayuda
    MenuSpec help;
    help.title = "Ayuda";
    {
        auto helpMode = entry(MenuCommand::HelpMode, "Ayuda en pantalla «?»");
        helpMode.checked = extras.helpMode;
        auto report = entry(MenuCommand::SaveDiagnostics, "Informe de diagnóstico…");
        auto notices = entry(MenuCommand::OpenNotices, "Avisos de terceros");
        auto versions = entry(MenuCommand::ShowVersions, "Versión y datos…");
        if (!extras.noticesAvailable)
            disable(notices, "no se encontró el archivo");
        if (extras.dialogOpen && report.enabled)
            disable(report, "diálogo abierto");
        if (!connected)
        {
            disable(helpMode, kNoLinkReason);
            disable(report, kNoLinkReason);
            disable(versions, kNoLinkReason);
        }
        help.items = {std::move(helpMode), std::move(report), std::move(notices), std::move(versions)};
    }

    return {std::move(file), std::move(view), std::move(audio), std::move(help)};
}
} // namespace backlinedsp::ui
