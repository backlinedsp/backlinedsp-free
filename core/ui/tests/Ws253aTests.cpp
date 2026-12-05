// WS-253 (a): lógica pura de los avisos menos intrusivos: la lista de avisos (`NoticeCenter`: vistos, rojo mientras el
// fallo siga vigente, tope, vaciado por sesión), la línea de motivo (`ReasonLine`: un mismo motivo no se apila, se
// borra sola), la tabla de canales (`channelFor`) y el reparto de la barra superior (con el indicador único «N cortes ·
// M avisos», N7 = Q, y sus niveles de acortado) y de la franja de modos con la línea de motivo. Sin JUCE. Nombres de
// TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/BarsLogic.h"
#include "backlinedsp/ui/rack/IndicatorLogic.h"
#include "backlinedsp/ui/rack/NoticeCenter.h"
#include "backlinedsp/ui/rack/NoticeRouting.h"
#include "backlinedsp/ui/rack/ReasonLine.h"
#include "backlinedsp/ui/rack/WindowLogic.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

namespace
{
CenterNotice entry(const std::string& key, const std::string& text = "t", bool affectsSound = false,
                   bool sessionScoped = true)
{
    return {key, NoticeRank::Engine, true, text, {}, true, affectsSound, sessionScoped};
}

TopBarMeasure barMeasure(int width, bool show, int soloW)
{
    TopBarMeasure m;
    m.width = width;
    m.gap = 8;
    m.ctl = 44;
    m.showMode = show;
    m.brandW = 80;
    m.nameW = 150;
    m.minNameW = 98;
    m.badgeFull = 190;
    m.badgeMedium = 120;
    m.badgeShort = 70;
    m.snapNameW = 110;
    m.snapNumW = 20;
    m.nextW = 110;
    m.chipW = 70;
    m.statusW = 316;      // CPU (130) + dos huecos + el indicador a su ancho completo
    m.counterW = 170;     // «7 cortes · 3 avisos»
    m.counterShortW = 92; // «7 · 3» con un icono por parte
    m.counterBadgeW = 44; // un icono con insignia
    m.showW = 96;
    m.panicW = 140;
    m.soloW = soloW;
    return m;
}

bool disjoint(const Span& a, const Span& b)
{
    return a.empty() || b.empty() || a.right() <= b.x || b.right() <= a.x;
}

std::vector<Span> parts(const TopBarPlan& p)
{
    std::vector<Span> out;
    for (const auto& s : {p.title, p.prev, p.block, p.next, p.status, p.solo, p.show, p.panic})
        if (!s.empty())
            out.push_back(s);
    return out;
}

ModeBarMeasure modeMeasure(int width, bool compact = false)
{
    ModeBarMeasure m;
    m.width = width;
    m.gap = 8;
    m.ctl = 44;
    m.modeLabelled = {110, 120, 100, 120, 120};
    m.libraryW = 44;
    m.helpW = 44;
    m.counterW = 150;
    m.latencyW = 110;
    m.compact = compact;
    return m;
}
} // namespace

// ---- la lista de avisos
// ----------------------------------------------------------------------------------------------

TEST_CASE("ws253a center: a new entry is unseen and lights the indicator amber with its count",
          "[ws253][ws253a][center]")
{
    NoticeCenter c;
    CHECK(c.state().look == AlertsLook::Off);
    CHECK(c.state().count == 0);
    CHECK(c.upsert(entry("a", "uno"), 1000));
    CHECK(c.upsert(entry("b", "dos"), 2000));
    const auto state = c.state();
    CHECK(state.look == AlertsLook::Amber);
    CHECK(state.count == 2);
    CHECK(c.find("a")->atMs == 1000);
    CHECK(c.find("b")->atMs == 2000);
    CHECK(c.unseenCount() == 2);
}

TEST_CASE("ws253a center: opening the list marks everything seen and the indicator goes off", "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("a"), 1);
    c.upsert(entry("b"), 2);
    CHECK(c.markAllSeen());
    CHECK(c.state().look == AlertsLook::Off);
    CHECK(c.state().count == 0);
    CHECK(c.size() == 2); // se quedan en la lista: es el historial de la sesion
    CHECK_FALSE(c.markAllSeen());
}

TEST_CASE("ws253a center: the same entry again is not new; a different text is", "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("a", "uno"), 1000);
    c.markAllSeen();
    CHECK_FALSE(c.upsert(entry("a", "uno"), 5000)); // nada cambia: ni vuelve a ser nuevo ni cambia su hora
    CHECK(c.state().look == AlertsLook::Off);
    CHECK(c.find("a")->atMs == 1000);
    CHECK(c.upsert(entry("a", "uno bis"), 6000)); // otro texto: es otro aviso
    CHECK(c.state().look == AlertsLook::Amber);
    CHECK(c.find("a")->atMs == 6000);
    CHECK(c.size() == 1); // se sustituye, no se duplica
    // Sólo el botón atenuado: sigue siendo el mismo aviso.
    c.markAllSeen();
    auto dimmed = entry("a", "uno bis");
    dimmed.actionEnabled = false;
    CHECK(c.upsert(dimmed, 7000));
    CHECK(c.state().look == AlertsLook::Off);
    CHECK(c.find("a")->atMs == 6000);
}

TEST_CASE("ws253a center: a failure that affects the sound keeps the indicator red until it is resolved",
          "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("note"), 1);
    c.upsert(entry("device.lost", "Se perdio la interfaz", true), 2);
    CHECK(c.state().look == AlertsLook::Red);
    CHECK(c.state().count == 2);
    CHECK(c.hasActiveFailure());
    // Abrir la lista lo marca visto, pero el rojo sigue mientras el fallo siga vigente.
    c.markAllSeen();
    CHECK(c.state().look == AlertsLook::Red);
    CHECK(c.state().count == 1);
    // Resuelto: se queda en la lista pero deja de estar en rojo.
    CHECK(c.resolve("device.lost"));
    CHECK_FALSE(c.resolve("device.lost"));
    CHECK(c.state().look == AlertsLook::Off);
    CHECK(c.size() == 2);
    CHECK_FALSE(c.find("device.lost")->active);
    // Si vuelve el mismo fallo, vuelve a ser nuevo y rojo.
    CHECK(c.upsert(entry("device.lost", "Se perdio la interfaz", true), 9));
    CHECK(c.state().look == AlertsLook::Red);
    CHECK(c.find("device.lost")->active);
}

TEST_CASE("ws253a center: opening another session clears the session entries and keeps the engine ones",
          "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("load.summary", "resumen", false, true), 1);
    c.upsert(entry("ui.loss", "interfaz", false, false), 2);
    CHECK(c.clearSession());
    CHECK(c.size() == 1);
    CHECK(c.contains("ui.loss"));
    CHECK_FALSE(c.clearSession());
    CHECK(c.remove("ui.loss"));
    CHECK_FALSE(c.remove("ui.loss"));
}

TEST_CASE("ws253a center: the cap drops the oldest entries and never a failure that is still active",
          "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("fallo", "fallo", true), 0);
    for (int i = 1; i <= static_cast<int>(NoticeCenter::kMaxEntries) + 10; ++i)
        c.upsert(entry("k" + std::to_string(i), "t" + std::to_string(i)), i);
    CHECK(c.size() == NoticeCenter::kMaxEntries);
    CHECK(c.contains("fallo"));
    CHECK_FALSE(c.contains("k1")); // la mas antigua de las normales se fue
    CHECK_FALSE(c.contains("k11"));
    CHECK(c.contains("k12"));
    CHECK(c.contains("k" + std::to_string(NoticeCenter::kMaxEntries + 10)));
}

TEST_CASE("ws253a center: the list puts the active failures first and the rest newest first", "[ws253][ws253a][center]")
{
    NoticeCenter c;
    c.upsert(entry("a"), 1);
    c.upsert(entry("fallo", "f", true), 2);
    c.upsert(entry("b"), 3);
    c.upsert(entry("c"), 4);
    const auto order = c.listOrder();
    REQUIRE(order.size() == 4);
    CHECK(order[0]->key == "fallo");
    CHECK(order[1]->key == "c");
    CHECK(order[2]->key == "b");
    CHECK(order[3]->key == "a");
    c.resolve("fallo");
    CHECK(c.listOrder()[0]->key == "c"); // resuelto: ya no manda
}

TEST_CASE("ws253a center: a replaced entry keeps its place in the arrival order and its key never duplicates",
          "[ws253][ws253a][center]")
{
    // Cobertura de los casos «ws223 queue: ... replaced by key» y «ws223c center: ... a replaced notice keeps its
    // place».
    NoticeCenter c;
    auto v1 = entry("ui.loss", "V1");
    v1.rank = NoticeRank::UiLost;
    auto v4 = entry("engine.version", "V4");
    v4.rank = NoticeRank::Version;
    c.upsert(v1, 1);
    c.upsert(v4, 2);
    auto v3 = entry("ui.loss", "V3");
    v3.rank = NoticeRank::UiGaveUp; // V3 sustituye a V1 (misma clave)
    CHECK(c.upsert(v3, 3));
    CHECK(c.size() == 2); // no se duplica
    CHECK(c.find("ui.loss")->rank == NoticeRank::UiGaveUp);
    CHECK(c.find("ui.loss")->text == "V3");
    const auto order = c.listOrder(); // lo más reciente por orden de llegada primero: V4 llegó después que V1/V3
    REQUIRE(order.size() == 2);
    CHECK(order[0]->key == "engine.version");
    CHECK(order[1]->key == "ui.loss");
    // Actualizar el texto de uno que ya estaba tampoco cambia su sitio.
    auto v4b = v4;
    v4b.text = "V4 otra vez";
    CHECK(c.upsert(v4b, 4));
    CHECK(c.listOrder()[0]->key == "engine.version");
    CHECK(c.remove("engine.version"));
    CHECK(c.size() == 1);
}

TEST_CASE("ws253a center: nothing expires with time and every entry up to the cap is kept in the order it came",
          "[ws253][ws253a][center]")
{
    // Cobertura de «ws223 queue: persistent notices do not expire / no persistent notice is ever dropped».
    NoticeCenter c;
    for (int i = 0; i < 12; ++i)
        c.upsert(entry("k" + std::to_string(i), "n" + std::to_string(i)), i * 1000);
    CHECK(c.size() == 12);
    // El reloj no interviene: la lista no tiene caducidad; ni una hora ni un día cambian lo que guarda.
    for (int i = 0; i < 12; ++i)
        CHECK_FALSE(c.upsert(entry("k" + std::to_string(i), "n" + std::to_string(i)), 86'400'000));
    CHECK(c.size() == 12);
    const auto order = c.listOrder();
    REQUIRE(order.size() == 12);
    for (int i = 0; i < 12; ++i)
        CHECK(order[static_cast<std::size_t>(i)]->key == "k" + std::to_string(11 - i)); // la última en llegar, arriba
    // Repetir el texto de uno ya guardado no lo renueva ni lo duplica.
    CHECK_FALSE(c.upsert(entry("k3", "n3"), 99));
    CHECK(c.size() == 12);
}

// ---- la linea de motivo
// ----------------------------------------------------------------------------------------------

TEST_CASE("ws253a reason: a reason appears, repeating it renews it without stacking, and it clears itself",
          "[ws253][ws253a][reason]")
{
    ReasonLine line;
    CHECK_FALSE(line.active());
    CHECK(line.post("Bloqueado en modo SHOW", ReasonKind::Error, 1000) == ReasonPost::Appeared);
    CHECK(line.active());
    CHECK(line.appearances() == 1);
    // El mismo motivo mientras sigue a la vista: no se apila ni vuelve a salir.
    CHECK(line.post("Bloqueado en modo SHOW", ReasonKind::Error, 2500) == ReasonPost::Renewed);
    CHECK(line.appearances() == 1);
    // Renovado a los 2,5 s: dura hasta 7,5 s.
    CHECK_FALSE(line.tick(7400));
    CHECK(line.active());
    CHECK(line.tick(7500));
    CHECK_FALSE(line.active());
    CHECK(line.text().empty());
    // Pasado el tiempo, el mismo motivo sale de nuevo.
    CHECK(line.post("Bloqueado en modo SHOW", ReasonKind::Error, 9000) == ReasonPost::Appeared);
    CHECK(line.appearances() == 2);
}

TEST_CASE("ws253a reason: another reason replaces the previous one in the same line", "[ws253][ws253a][reason]")
{
    ReasonLine line;
    line.post("uno", ReasonKind::Error, 0);
    CHECK(line.post("dos", ReasonKind::Hint, 100) == ReasonPost::Appeared);
    CHECK(line.text() == "dos"); // una sola linea: nunca dos a la vez
    CHECK(line.kind() == ReasonKind::Hint);
    CHECK(line.appearances() == 2);
    line.post("", ReasonKind::Error, 200); // un texto vacio no hace nada
    CHECK(line.text() == "dos");
}

TEST_CASE("ws253a reason: the touched control stays marked a moment, also when the reason is renewed",
          "[ws253][ws253a][reason]")
{
    ReasonLine line;
    CHECK_FALSE(line.flashing(0));
    line.post("x", ReasonKind::Error, 1000);
    CHECK(line.flashing(1000));
    CHECK(line.flashing(1000 + ReasonLine::kFlashMs - 1));
    CHECK_FALSE(line.flashing(1000 + ReasonLine::kFlashMs));
    line.post("x", ReasonKind::Error, 3000); // otro toque sobre lo mismo: se marca otra vez
    CHECK(line.flashing(3100));
    CHECK(ReasonLine::kFlashMs < 1000); // un instante, sin animacion llamativa
    CHECK(ReasonLine::kShowMs <= 6000); // a los pocos segundos
}

// ---- la tabla de canales
// ---------------------------------------------------------------------------------------------

TEST_CASE("ws253a routing: no floating boxes, only the reason line, the list or nothing", "[ws253][ws253a][routing]")
{
    CHECK(channelFor(NoticeClass::Confirmation) == NoticeChannel::None);
    CHECK(channelFor(NoticeClass::CommandError) == NoticeChannel::ReasonLine);
    CHECK(channelFor(NoticeClass::GestureHint) == NoticeChannel::ReasonLine);
    CHECK(channelFor(NoticeClass::Event) == NoticeChannel::AlertList);
    CHECK(channelFor(NoticeClass::Failure) == NoticeChannel::AlertList);
}

// ---- el indicador único «N cortes · M avisos» (N7 = Q)
// -----------------------------------------------------------------------------------

namespace
{
AlertsState alertsOf(AlertsLook look, int count)
{
    AlertsState a;
    a.look = look;
    a.count = count;
    return a;
}

/// Orden de la escalera de acortado de la barra superior (de lo más a lo menos ancho).
int rank(const TopBarPlan& p)
{
    const int level = static_cast<int>(p.level);
    const int ind = static_cast<int>(p.indicator);
    if (ind == 0)
        return level; // Full (0), sin nombre del show (1), sin estado (2)
    if (ind == 1)
        return 3;     // (NoStatus, Short)
    return level + 2; // (NoStatus, Badge)=4, (NoNext, Badge)=5, (NumberOnly, Badge)=6, (TightGaps, Badge)=7,
                      // (TighterGaps, Badge)=8
}

int indicatorWidthOf(const TopBarMeasure& m, IndicatorLevel level)
{
    return level == IndicatorLevel::Full ? m.counterW
                                         : (level == IndicatorLevel::Short ? m.counterShortW : m.counterBadgeW);
}
} // namespace

TEST_CASE("ws253q indicator: Full reads N cortes and, only with unseen alerts, adds the M avisos part",
          "[ws253][ws253q][indicator]")
{
    using namespace indicator;
    // Sin avisos: el contador de cortes de siempre.
    auto l = labelFor(true, 0, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Full);
    CHECK(l.cuts == "0 cortes");
    CHECK(l.alerts.empty());
    CHECK_FALSE(l.hasAlerts);
    l = labelFor(true, 1, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Full);
    CHECK(l.cuts == "1 corte");
    // Con avisos: «7 cortes · 3 avisos» (dos partes).
    l = labelFor(true, 7, alertsOf(AlertsLook::Amber, 3), IndicatorLevel::Full);
    CHECK(l.cuts == "7 cortes");
    CHECK(l.alerts == "3 avisos");
    CHECK(l.hasAlerts);
    CHECK(labelFor(true, 7, alertsOf(AlertsLook::Amber, 1), IndicatorLevel::Full).alerts == "1 aviso");
    CHECK(labelFor(true, 7, alertsOf(AlertsLook::Red, 150), IndicatorLevel::Full).alerts == "99+ avisos");
    // Sin medida de audio (cerrado y sin cortes) no hay parte de cortes: o los avisos, o «Avisos» (la entrada a la
    // lista).
    l = labelFor(false, 0, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Full);
    CHECK(l.cuts.empty());
    CHECK(l.alerts == "Avisos");
    CHECK_FALSE(l.hasAlerts);
    l = labelFor(false, 0, alertsOf(AlertsLook::Amber, 2), IndicatorLevel::Full);
    CHECK(l.cuts.empty());
    CHECK(l.alerts == "2 avisos");
    // Un estado apagado con cuenta residual no pinta avisos.
    CHECK(labelFor(true, 3, alertsOf(AlertsLook::Off, 2), IndicatorLevel::Full).alerts.empty());
}

TEST_CASE("ws253q indicator: Short is N . M with one number per part and Badge is a number on an icon",
          "[ws253][ws253q][indicator]")
{
    using namespace indicator;
    auto l = labelFor(true, 7, alertsOf(AlertsLook::Amber, 3), IndicatorLevel::Short);
    CHECK(l.cuts == "7");
    CHECK(l.alerts == "3");
    l = labelFor(true, 7, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Short);
    CHECK(l.cuts == "7");
    CHECK(l.alerts.empty());
    l = labelFor(false, 0, alertsOf(AlertsLook::Amber, 120), IndicatorLevel::Short);
    CHECK(l.cuts.empty());
    CHECK(l.alerts == "99+");
    // Insignia (N12, ronda 6): enseña el número de CORTES; los avisos se marcan con un punto (y con el color). Sin
    // cortes que contar, con avisos, la insignia es la cuenta de avisos (con la campana); sin nada, ninguna.
    l = labelFor(true, 7, alertsOf(AlertsLook::Amber, 3), IndicatorLevel::Badge);
    CHECK(l.badge == "7");
    CHECK(l.badgeOf == BadgeOf::Cuts);
    CHECK(l.alertsMark);
    l = labelFor(true, 7, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge);
    CHECK(l.badge == "7");
    CHECK(l.badgeOf == BadgeOf::Cuts);
    CHECK_FALSE(l.alertsMark);
    CHECK(labelFor(true, 0, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge).badge.empty());
    CHECK(labelFor(false, 0, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge).badge.empty());
    CHECK(labelFor(false, 0, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge).badgeOf == BadgeOf::None);
    // Con 0 cortes y avisos: la cuenta de avisos, con la campana y sin punto (el punto sería redundante).
    l = labelFor(true, 0, alertsOf(AlertsLook::Amber, 3), IndicatorLevel::Badge);
    CHECK(l.badge == "3");
    CHECK(l.badgeOf == BadgeOf::Alerts);
    CHECK_FALSE(l.alertsMark);
    l = labelFor(false, 0, alertsOf(AlertsLook::Red, 130), IndicatorLevel::Badge);
    CHECK(l.badge == "99+");
    CHECK(l.badgeOf == BadgeOf::Alerts);
    // Con fallo vigente (rojo) y cortes: sigue enseñando los CORTES, con el punto de que hay avisos.
    l = labelFor(true, 7, alertsOf(AlertsLook::Red, 130), IndicatorLevel::Badge);
    CHECK(l.badge == "7");
    CHECK(l.alertsMark);
    // En Badge las partes van vacías (todo lo dice la insignia) pero se sabe qué hay.
    l = labelFor(true, 7, alertsOf(AlertsLook::Amber, 3), IndicatorLevel::Badge);
    CHECK(l.cuts.empty());
    CHECK(l.alerts.empty());
    CHECK(l.hasCuts);
    CHECK(l.hasAlerts);
    // El ancho no baila de 1 a 99 avisos: se reserva el texto más ancho.
    CHECK(alertsReserve(IndicatorLevel::Full) == "99+ avisos");
    CHECK(alertsReserve(IndicatorLevel::Short) == "99+");
    CHECK(alertsReserve(IndicatorLevel::Badge).empty());
}

TEST_CASE("ws253q indicator: the accessible name always says the whole sentence, never only the colour",
          "[ws253][ws253q][indicator]")
{
    using namespace indicator;
    CutsSummary s;
    s.total = 3;
    // Sin avisos es exactamente el del contador de cortes de siempre.
    CHECK(accessibleName(true, s, alertsOf(AlertsLook::Off, 0), false) ==
          "3 cortes de audio. Abrir el panel de cortes");
    CHECK(accessibleName(true, s, alertsOf(AlertsLook::Off, 0), true) ==
          "3 cortes de audio. Cerrar el panel de cortes");
    // Con avisos suma los avisos y, en rojo, que afectan al sonido.
    const auto amber = accessibleName(true, s, alertsOf(AlertsLook::Amber, 2), false);
    CHECK(amber.find("3 cortes de audio") != std::string::npos);
    CHECK(amber.find("2 avisos sin ver") != std::string::npos);
    CHECK(amber.find("sonido") == std::string::npos);
    CHECK(amber.find("Abrir el panel de avisos y cortes") != std::string::npos);
    const auto red = accessibleName(true, s, alertsOf(AlertsLook::Red, 1), true);
    CHECK(red.find("1 aviso sin ver") != std::string::npos);
    CHECK(red.find("afecta al sonido") != std::string::npos);
    CHECK(red.find("Cerrar el panel de avisos y cortes") != std::string::npos);
    // Sin medida de audio y sin avisos.
    CHECK(accessibleName(false, s, alertsOf(AlertsLook::Off, 0), false) ==
          "Avisos: ninguno. Abrir el panel de avisos y cortes");
}

TEST_CASE("ws253q bar: the indicator shortens by levels before anything is clipped, the show name goes first",
          "[ws253][ws253q][bars][n7]")
{
    // Escalera: nombre del show, estado, rótulo corto «7 · 3», «sig.» y chip, nombre del cue (queda el número), hueco
    // apretado y, sólo al final, icono con insignia. SHOW, PÁNICO, el indicador de solo y el bloque del cue no se
    // recortan.
    bool seen[9] = {};
    for (const bool show : {false, true})
        for (const int soloW : {0, 150, 230})
        {
            int previous = 0;
            for (int width = 1800; width >= 300; --width)
            {
                const auto m = barMeasure(width, show, soloW);
                const auto plan = planTopBar(m);
                INFO("ancho " << width << (show ? " con SHOW" : "") << " solo " << soloW);
                const int r = rank(plan);
                if (!plan.fits)
                {
                    CHECK(r == 8); // por debajo de lo que cabe se queda en el último nivel
                    break;
                }
                CHECK(r >= previous); // más estrecho nunca recorta menos
                previous = r;
                seen[r] = true;
                // El nombre del show cede antes que el rótulo; el rótulo, antes que el bloque del cue.
                if (plan.indicator != IndicatorLevel::Full)
                    CHECK_FALSE(plan.showName);
                if (static_cast<int>(plan.level) >= static_cast<int>(TopBarLevel::NoNext))
                    CHECK(plan.indicator != IndicatorLevel::Full);
                // El indicador mide lo de su nivel y es lo último que se va del estado.
                const int indW = indicatorWidthOf(m, plan.indicator);
                CHECK(plan.status.width == (plan.showStatus ? m.statusW - m.counterW + indW : indW));
                // Las piezas fijas no se recortan en ningún nivel.
                CHECK(plan.show.width == m.showW);
                CHECK(plan.panic.width == m.panicW);
                if (soloW > 0)
                    CHECK(plan.solo.width == soloW);
                CHECK_FALSE(plan.block.empty());
                const auto spans = parts(plan);
                for (std::size_t i = 0; i < spans.size(); ++i)
                {
                    CHECK(spans[i].x >= 0);
                    CHECK(spans[i].right() <= width);
                    for (std::size_t j = i + 1; j < spans.size(); ++j)
                        CHECK(disjoint(spans[i], spans[j]));
                }
                // Con el hueco apretado (TightGaps) siguen separados por un hueco entero (medio con TighterGaps).
                if (plan.level >= TopBarLevel::TightGaps)
                {
                    const int seam = plan.level == TopBarLevel::TighterGaps ? m.gap / 2 : m.gap;
                    CHECK(plan.status.right() + seam <= plan.show.x);
                    if (soloW > 0)
                        CHECK(plan.solo.right() + seam <= plan.status.x);
                }
            }
        }
    // Cada nivel de la escalera se alcanza de verdad (sin ellos la prueba no demostraría nada).
    for (int r : {0, 1, 2, 3, 4, 5, 6, 7, 8})
        CHECK(seen[r]);
}

TEST_CASE("ws253q bar: with no shorter levels given the plan is the one of before (old callers keep working)",
          "[ws253][ws253q][bars]")
{
    for (const bool show : {false, true})
        for (int width = 1500; width >= 500; width -= 5)
        {
            auto m = barMeasure(width, show, 150);
            m.counterShortW = 0;
            m.counterBadgeW = 0;
            const auto plan = planTopBar(m);
            if (!plan.fits)
                break;
            CHECK(plan.indicator == IndicatorLevel::Full); // sin anchos más cortos no hay nada que acortar
            CHECK(plan.status.width == (plan.showStatus ? m.statusW : m.counterW));
        }
}

// ---- franja de modos con la linea de motivo
// --------------------------------------------------------------------------

TEST_CASE("ws253a modebar: the strip is the one of before, the library sits next to the palette and nothing overlaps",
          "[ws253][ws253a][bars]")
{
    // N7 = Q: el indicador ya no está en la franja de modos: el plan es el de antes de la ronda 3.
    for (const bool compact : {false, true})
        for (int width = 500; width <= 1900; width += 20)
        {
            INFO("ancho " << width << (compact ? " compacta" : ""));
            const auto m = modeMeasure(width, compact);
            const auto plan = planModeBar(m);
            if (!plan.fits)
                continue;
            CHECK(plan.library.right() + m.gap == plan.palette.x);
            if (!plan.latency.empty())
                CHECK(plan.latency.right() + 2 * m.gap == plan.library.x);
            std::vector<Span> spans{plan.library, plan.palette, plan.settings, plan.help};
            if (!plan.counter.empty())
                spans.push_back(plan.counter);
            if (!plan.latency.empty())
                spans.push_back(plan.latency);
            for (const auto& s : plan.mode)
                spans.push_back(s);
            for (std::size_t a = 0; a < spans.size(); ++a)
            {
                CHECK(spans[a].x >= 0);
                CHECK(spans[a].right() <= width);
                for (std::size_t b = a + 1; b < spans.size(); ++b)
                    CHECK(disjoint(spans[a], spans[b]));
            }
        }
}

TEST_CASE("ws253a modebar: the counter and the latency give way before the modes", "[ws253][ws253a][bars]")
{
    // Al estrechar la franja se van primero el contador y después la latencia.
    bool lostCounter = false, lostLatency = false;
    for (int width = 1500; width >= 500; width -= 10)
    {
        const auto plan = planModeBar(modeMeasure(width));
        if (!plan.fits)
            break;
        if (plan.counter.empty())
            lostCounter = true;
        if (plan.latency.empty())
        {
            CHECK(lostCounter); // la latencia nunca se va antes que el contador
            lostLatency = true;
        }
    }
    CHECK(lostCounter);
    CHECK(lostLatency);
}

TEST_CASE("ws253a modebar: the reason line takes the free gap between the last mode and the right icons",
          "[ws253][ws253a][bars]")
{
    for (const bool compact : {false, true})
        for (int width = 700; width <= 1900; width += 50)
        {
            INFO("ancho " << width << (compact ? " compacta" : ""));
            const auto plan = planModeBar(modeMeasure(width, compact));
            if (!plan.fits)
                continue;
            if (plan.reason.empty())
                continue;
            const Span lastMode = plan.mode[kModeBarCount - 1];
            CHECK(plan.reason.x >= lastMode.right());
            CHECK(plan.reason.right() <= plan.library.x); // recupera el hueco que ocupaba el botón de la ronda 3
            CHECK(plan.reason.right() <= width);
            // No pisa nada de la franja.
            for (const auto& s : {plan.library, plan.palette, plan.settings, plan.help})
                CHECK(disjoint(plan.reason, s));
            for (const auto& s : plan.mode)
                CHECK(disjoint(plan.reason, s));
        }
}

TEST_CASE("ws253a modebar: a wide window leaves a reason line of a useful width", "[ws253][ws253a][bars]")
{
    const auto plan = planModeBar(modeMeasure(1400));
    REQUIRE_FALSE(plan.reason.empty());
    CHECK(plan.reason.width >= 300);
}

// ---- ronda 6: N10 (ancho mínimo de la ventana), N14 (orden de acortado)
// -------------------------------------------------

TEST_CASE(
    "ws253r6 window: minTopBarWidth is the narrowest width at which planTopBar fits, found with planTopBar itself",
    "[ws253][ws253r6][bars][n10]")
{
    for (const bool show : {false, true})
        for (const int soloW : {0, 150, 230, 400})
        {
            const auto m = barMeasure(1000, show, soloW);
            const int need = minTopBarWidth(m);
            INFO("solo " << soloW << (show ? " con SHOW" : "") << " necesita " << need);
            auto at = m;
            at.width = need;
            CHECK(planTopBar(at).fits);
            at.width = need - 1;
            CHECK_FALSE(planTopBar(at).fits); // lo justo: un píxel menos ya no cabe
            // A ese ancho se usa el último escalón de la escalera (huecos a la mitad con el rótulo en icono).
            at.width = need;
            CHECK(planTopBar(at).level == TopBarLevel::TighterGaps);
            CHECK(planTopBar(at).indicator == IndicatorLevel::Badge);
            // Un ancho dado en la medida no cambia el resultado.
            auto other = m;
            other.width = 77;
            CHECK(minTopBarWidth(other) == need);
        }
    // Más ancho de pieza fija pide más ventana (monótono).
    CHECK(minTopBarWidth(barMeasure(1000, true, 230)) > minTopBarWidth(barMeasure(1000, true, 0)));
    CHECK(minTopBarWidth(barMeasure(1000, true, 0)) > minTopBarWidth(barMeasure(1000, false, 0)));
}

TEST_CASE("ws253r6 window: the required width raises the minimum only upwards and a narrower saved window opens at it",
          "[ws253][ws253r6][window][n10]")
{
    // Sin ancho pedido (o menor que el de la densidad) nada cambia: letra normal y grande conservan 1024 / 1180.
    CHECK(minimumWindowSize(Density::Normal, 0) == WindowSize{1024, 640});
    CHECK(minimumWindowSize(Density::Normal, 900) == WindowSize{1024, 640});
    CHECK(minimumWindowSize(Density::Compact, 1000) == WindowSize{1024, 640});
    CHECK(minimumWindowSize(Density::Touch, 1100) == WindowSize{1180, 720});
    // Con letra XL sube lo pedido y el alto no cambia.
    CHECK(minimumWindowSize(Density::Normal, 1150) == WindowSize{1150, 640});
    CHECK(minimumWindowSize(Density::Touch, 1300) == WindowSize{1300, 720});
    // Una ventana guardada más estrecha que el mínimo de la letra se abre a ese mínimo (ancho), sin tocar el alto.
    const std::vector<WindowRect> big{{0, 0, 1920, 1040}};
    const auto opened = placeWindow(SavedWindow{100, 100, 1100, 700}, big, Density::Normal, 1150);
    CHECK(opened.width == 1150);
    CHECK(opened.height == 700);
    CHECK(big[0].x <= opened.x);
    CHECK(opened.right() <= big[0].right());
    // Sin ancho pedido es lo de siempre.
    CHECK(placeWindow(SavedWindow{100, 100, 1100, 700}, big, Density::Normal).width == 1100);
    // Una ventana guardada más ancha que el mínimo no cambia.
    CHECK(placeWindow(SavedWindow{100, 100, 1500, 700}, big, Density::Normal, 1150).width == 1500);
    // Sin posición guardada (primer arranque) también respeta el mínimo de la letra.
    CHECK(placeWindow(std::nullopt, {{0, 0, 1200, 800}}, Density::Normal, 1150).width >= 1150);
    // Pantalla más pequeña que el mínimo de la letra: manda la pantalla (la ventana cabe antes que respetar el mínimo;
    // la barra superior recorta lo que no cabe como siempre). Nunca se sale del área útil.
    CHECK(effectiveMinimum(Density::Normal, {0, 0, 1024, 728}, 1150) == WindowSize{1024, 640});
    CHECK(effectiveMinimum(Density::Normal, {0, 0, 1366, 728}, 1150) == WindowSize{1150, 640});
    const auto small = placeWindow(SavedWindow{0, 0, 1366, 700}, {{0, 0, 1024, 728}}, Density::Normal, 1150);
    CHECK(small.width == 1024);
    CHECK(small.right() <= 1024);
}

TEST_CASE("ws253r6 n14: the indicator label shortens before the cue loses its name, and the show name goes first",
          "[ws253][ws253r6][bars][n14]")
{
    // Orden pactado (N14): nombre del show, estado, rótulo del indicador (A -> B), y sólo después el
    // nombre del cue («sig.» y nombre: queda el número). Se recorre el ancho de mayor a menor y se anota dónde ocurre
    // cada cosa.
    for (const bool show : {false, true})
        for (const int soloW : {0, 150, 230})
        {
            int widthLabelShortened = -1, widthCueLostNext = -1, widthCueNumberOnly = -1, widthNameLost = -1;
            for (int width = 1800; width >= 300; --width)
            {
                const auto plan = planTopBar(barMeasure(width, show, soloW));
                if (!plan.fits)
                    break;
                if (widthNameLost < 0 && !plan.showName)
                    widthNameLost = width;
                if (widthLabelShortened < 0 && plan.indicator != IndicatorLevel::Full)
                    widthLabelShortened = width;
                if (widthCueLostNext < 0 && !plan.showNext)
                    widthCueLostNext = width;
                if (widthCueNumberOnly < 0 && plan.numberOnly)
                    widthCueNumberOnly = width;
            }
            INFO("solo " << soloW << (show ? " con SHOW" : ""));
            REQUIRE(widthNameLost > 0);
            REQUIRE(widthLabelShortened > 0);
            REQUIRE(widthCueLostNext > 0);
            REQUIRE(widthCueNumberOnly > 0);
            CHECK(widthNameLost >= widthLabelShortened);    // el nombre del show cede antes (o a la vez) que el rótulo
            CHECK(widthLabelShortened >= widthCueLostNext); // el rótulo se acorta antes de perder «sig.»
            CHECK(widthLabelShortened >= widthCueNumberOnly); // ... y antes de que el cue pierda su nombre
        }
}

TEST_CASE("ws253r6 n11 n12 glyphs: each part has its own icon shape, the badge follows what its number counts",
          "[ws253][ws253r6][indicator][n11][n12]")
{
    using namespace indicator;
    // N11: el icono de avisos no se parece a ninguno de los de cortes, tengan o no cortes que preocupen.
    for (const bool worry : {false, true})
    {
        CHECK(cutsGlyph(worry) != alertsGlyph());
        CHECK(alertsGlyph() == Glyph::Bell);
    }
    CHECK(cutsGlyph(false) == Glyph::Check);
    CHECK(cutsGlyph(true) == Glyph::Warning);
    // N12: la insignia con el número de cortes lleva el icono de cortes; con el de avisos, la campana.
    for (const bool worry : {false, true})
    {
        CHECK(badgeGlyph(BadgeOf::Cuts, worry) == cutsGlyph(worry));
        CHECK(badgeGlyph(BadgeOf::Alerts, worry) == Glyph::Bell);
    }
    // El nombre accesible sigue diciendo la frase entera (el número de cortes Y los avisos), no sólo el color ni el
    // punto.
    CutsSummary s;
    s.total = 7;
    const auto name = accessibleName(true, s, alertsOf(AlertsLook::Amber, 3), false);
    CHECK(name.find("7 cortes de audio") != std::string::npos);
    CHECK(name.find("3 avisos sin ver") != std::string::npos);
}

TEST_CASE("ws253r6b window: a wider cue number asks for a wider window, digit by digit", "[ws253][ws253r6b][bars][n10]")
{
    // Cada cifra del número de cue (el bloque en «sólo número») suma su ancho al mínimo de la barra: nunca lo reduce.
    int previous = 0;
    for (const int digits : {1, 2, 3, 4})
    {
        auto m = barMeasure(1000, true, 230);
        m.snapNumW = 10 * digits;
        const int need = minTopBarWidth(m);
        INFO(digits << " cifra(s) necesita " << need);
        CHECK(need > previous);
        previous = need;
        m.width = need;
        CHECK(planTopBar(m).fits);
        m.width = need - 1;
        CHECK_FALSE(planTopBar(m).fits);
    }
}

TEST_CASE(
    "ws253r7 indicator: the cuts number is capped at 999+ in the short label and the badge, like the alerts at 99+",
    "[ws253][ws253r7][indicator]")
{
    using namespace indicator;
    CHECK(cutsNumber(7) == "7");
    CHECK(cutsNumber(999) == "999");
    CHECK(cutsNumber(1000) == "999+");
    CHECK(cutsNumber(1'500'000) == "999+");
    CHECK(labelFor(true, 150, alertsOf(AlertsLook::Amber, 130), IndicatorLevel::Short).cuts == "150");
    CHECK(labelFor(true, 1500, alertsOf(AlertsLook::Amber, 130), IndicatorLevel::Short).cuts == "999+");
    CHECK(labelFor(true, 1500, alertsOf(AlertsLook::Amber, 130), IndicatorLevel::Short).alerts == "99+");
    CHECK(labelFor(true, 1500, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge).badge == "999+");
    CHECK(labelFor(true, 150, alertsOf(AlertsLook::Off, 0), IndicatorLevel::Badge).badge == "150");
}

TEST_CASE(
    "ws253r7b bar: the solo indicator yields towards its minimum after the label and the cue name, never below it",
    "[ws253][ws253r7b][bars][n10]")
{
    auto base = barMeasure(1000, true, 300);
    base.soloMinW = 200;
    auto noMin = base;
    noMin.soloMinW = 0;
    // Con mínimo, la barra cabe en menos ancho que sin él (cede el nombre del canal, no la ventana).
    CHECK(minTopBarWidth(base) < minTopBarWidth(noMin));
    CHECK(minTopBarWidth(base) >= minTopBarWidth(noMin) - (300 - 200));
    bool shrunkSeen = false;
    for (int width = 1800; width >= minTopBarWidth(base); --width)
    {
        auto m = base;
        m.width = width;
        const auto plan = planTopBar(m);
        INFO("ancho " << width);
        REQUIRE(plan.fits);
        CHECK(plan.solo.width >= 200);
        CHECK(plan.solo.width <= 300);
        CHECK((plan.soloShrunk == (plan.solo.width < 300)));
        if (plan.soloShrunk)
        {
            shrunkSeen = true;
            // Cede después de acortar el rótulo y de que el cue pierda su nombre.
            CHECK(plan.indicator != IndicatorLevel::Full);
            CHECK(plan.numberOnly);
        }
        const auto spans = parts(plan);
        for (std::size_t i = 0; i < spans.size(); ++i)
        {
            CHECK(spans[i].x >= 0);
            CHECK(spans[i].right() <= width);
            for (std::size_t j = i + 1; j < spans.size(); ++j)
                CHECK(disjoint(spans[i], spans[j]));
        }
    }
    CHECK(shrunkSeen);
    // Con un ancho amplio usa el preferido; sin mínimo declarado el plan es el de antes.
    auto wide = base;
    wide.width = 1800;
    CHECK(planTopBar(wide).solo.width == 300);
    CHECK_FALSE(planTopBar(wide).soloShrunk);
    for (int width = 1800; width >= 700; width -= 7)
    {
        auto a = noMin;
        a.width = width;
        auto b = noMin;
        b.width = width;
        b.soloMinW = 300; // mínimo == preferido: tampoco cede
        CHECK(planTopBar(a).solo.width == planTopBar(b).solo.width);
        CHECK(planTopBar(a).level == planTopBar(b).level);
    }
}
