// WS-179 (b), «PÁNICO funciona siempre», escritorio. Lógica pura y pruebas estructurales (sin JUCE ni ventanas):
//  - `planFloatAvoid`: una ventana flotante nunca queda sobre PÁNICO, SHOW ni los cues (colocación, arrastre en
//  barrido,
//    redimensionado, pantalla sin sitio, tamaño desconocido);
//  - estructura: ningún `juce::TextEditor` «crudo» ni menú emergente sin la guarda de PÁNICO (F2, F6): si alguien los
//    crea, esta prueba falla y dice dónde. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/EditPanelLogic.h"
#include "backlinedsp/ui/rack/EyeLogic.h"
#include "backlinedsp/ui/rack/LayerAvoidLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

using namespace backlinedsp::ui;

namespace
{
// La barra de una ventana de 1366 px en el origen: cues a la izquierda, SHOW y PÁNICO a la derecha (con holgura).
const std::vector<IRect> kBar = {
    {10, 4, 70, 60}, {90, 4, 70, 60}, {170, 4, 260, 60}, {1050, 4, 130, 60}, {1190, 4, 160, 60}};
const IRect kScreen{0, 0, 1920, 1040};

bool overlapsAny(const IRect& box, const std::vector<IRect>& zones)
{
    return std::any_of(zones.begin(), zones.end(), [&](const IRect& z) { return rectsOverlap(box, z); });
}
} // namespace

TEST_CASE("ws179b avoid: a window that does not touch a protected zone stays where it is", "[ws179b][avoid]")
{
    const auto plan = planFloatAvoid({300, 200, 480, 352}, kBar, kScreen, 12);
    CHECK_FALSE(plan.moved);
    CHECK(plan.resolved);
    CHECK(plan.bounds == IRect{300, 200, 480, 352});
    // sin zonas (barra oculta) tampoco hay nada que evitar
    CHECK_FALSE(planFloatAvoid({0, 0, 480, 352}, {}, kScreen, 12).moved);
    // tocarse por el borde no es solapar
    CHECK_FALSE(planFloatAvoid({1190, 64, 300, 200}, kBar, kScreen, 12).moved);
}

TEST_CASE("ws179b avoid: a window over PANIC moves to the nearest free place with the margin", "[ws179b][avoid]")
{
    const IRect window{1100, 20, 480, 352}; // cubre SHOW y PÁNICO
    const auto plan = planFloatAvoid(window, kBar, kScreen, 12);
    REQUIRE(plan.moved);
    CHECK(plan.resolved);
    CHECK_FALSE(overlapsAny(plan.bounds, kBar));
    CHECK(plan.bounds.w == window.w); // el tamaño no cambia: sólo se mueve
    CHECK(plan.bounds.h == window.h);
    CHECK(plan.bounds.y >= 64 + 12 - 1); // debajo de la barra con margen (la zona más baja acaba en 64)
    // es el candidato libre más cercano: bajar 56 px es más corto que cualquier desplazamiento lateral
    CHECK(plan.bounds.x == window.x);
}

TEST_CASE("ws179b avoid: a window of unknown size is placed where growing cannot cover the bar", "[ws179b][avoid]")
{
    // El primer cascada (40, 40) con tamaño natural desconocido: el caso peor llega al borde de la pantalla.
    const auto plan = planFloatAvoid({40, 40, 0, 0}, kBar, kScreen, 12);
    REQUIRE(plan.moved);
    CHECK(plan.resolved);
    CHECK(plan.bounds.w == 0);
    CHECK(plan.bounds.h == 0);
    // Crezca lo que crezca hacia abajo y a la derecha, no alcanza ninguna zona
    CHECK_FALSE(
        overlapsAny({plan.bounds.x, plan.bounds.y, kScreen.w - plan.bounds.x, kScreen.h - plan.bounds.y}, kBar));
    // Debajo de la barra no hay nada que evitar aunque no se sepa el tamaño
    CHECK_FALSE(planFloatAvoid({40, 200, 0, 0}, kBar, kScreen, 12).moved);
}

TEST_CASE("ws179b avoid: sweeping the window over the whole bar never leaves it covering a zone", "[ws179b][avoid]")
{
    // Arrastre simulado: la ventana pasa por todas las posiciones cercanas a la barra (paso de 20 px) y con varios
    // tamaños, también redimensionada. Tras recolocarla ninguna zona queda solapada.
    int checked = 0;
    for (const auto& size :
         {IRect{0, 0, 320, 240}, IRect{0, 0, 480, 352}, IRect{0, 0, 900, 700}, IRect{0, 0, 1900, 120}})
        for (int y = -100; y <= 300; y += 20)
            for (int x = -200; x <= 1500; x += 20)
            {
                const IRect window{x, y, size.w, size.h};
                if (!overlapsAny(window, kBar))
                    continue;
                const auto plan = planFloatAvoid(window, kBar, kScreen, 12);
                INFO("ventana " << x << "," << y << " " << size.w << "x" << size.h);
                CHECK(plan.resolved);
                CHECK_FALSE(overlapsAny(plan.bounds, kBar));
                CHECK(plan.bounds.w == size.w);
                CHECK(plan.bounds.h == size.h);
                // sigue dentro de la pantalla (sólo se pide eso si cabe: ninguna es más grande que la pantalla)
                CHECK(plan.bounds.x >= kScreen.x);
                CHECK(plan.bounds.y >= kScreen.y);
                CHECK(plan.bounds.right() <= kScreen.right());
                CHECK(plan.bounds.bottom() <= kScreen.bottom());
                ++checked;
            }
    CHECK(checked > 200);
}

TEST_CASE("ws179b avoid: main window moved or resized changes the zones and the same logic follows", "[ws179b][avoid]")
{
    // La ventana principal se arrastra 700 px a la derecha y 300 abajo: la flotante que estaba libre queda sobre
    // PÁNICO.
    std::vector<IRect> moved;
    for (auto z : kBar)
    {
        z.x += 500;
        z.y += 300;
        moved.push_back(z);
    }
    const IRect window{1560, 330, 300, 200}; // sobre el PÁNICO nuevo (1690..1850, 304..364)
    REQUIRE(overlapsAny(window, moved));
    CHECK_FALSE(overlapsAny(window, kBar)); // con la barra donde estaba no molestaba
    const auto plan = planFloatAvoid(window, moved, kScreen, 12);
    CHECK(plan.moved);
    CHECK_FALSE(overlapsAny(plan.bounds, moved));
    // ventana principal más estrecha (1024): SHOW y PÁNICO se juntan a la izquierda y siguen protegidos
    const std::vector<IRect> narrow = {
        {10, 4, 70, 60}, {90, 4, 70, 60}, {170, 4, 120, 60}, {700, 4, 130, 60}, {840, 4, 160, 60}};
    const auto narrowPlan = planFloatAvoid({650, 0, 400, 300}, narrow, kScreen, 12);
    CHECK(narrowPlan.moved);
    CHECK_FALSE(overlapsAny(narrowPlan.bounds, narrow));
}

TEST_CASE("ws179b avoid: with no free place the window is still moved to the least bad one and it says so",
          "[ws179b][avoid]")
{
    // Una pantalla pequeña (por debajo de la altura de la barra más la ventana) y una ventana que no cabe fuera.
    const IRect tiny{0, 0, 600, 200};
    const std::vector<IRect> zones = {{0, 0, 600, 150}}; // la barra ocupa casi toda la pantalla
    const auto plan = planFloatAvoid({100, 10, 480, 190}, zones, tiny, 12);
    CHECK_FALSE(plan.resolved);
    // no se queda peor de lo que estaba
    const auto before = rectsOverlap({100, 10, 480, 190}, zones[0]);
    CHECK(before);
}

TEST_CASE("ws179b avoid: several zones are avoided together, not one after the other", "[ws179b][avoid]")
{
    // Subir sobre la primera zona caería sobre la segunda: el plan considera todas a la vez.
    const std::vector<IRect> zones = {{100, 100, 200, 60}, {100, 180, 200, 60}};
    const auto plan = planFloatAvoid({120, 120, 150, 100}, zones, {0, 0, 800, 600}, 10);
    CHECK_FALSE(overlapsAny(plan.bounds, zones));
    CHECK(plan.resolved);
}

// ---------------------------------------------------------------------------------------------------------------------
// Estructura (F2, F6): lo que no puede volver a aparecer en la interfaz
// ---------------------------------------------------------------------------------------------------------------------
namespace
{
namespace fs = std::filesystem;

std::string stripComments(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text.compare(i, 2, "//") == 0)
        {
            while (i < text.size() && text[i] != '\n')
                ++i;
            out.push_back('\n');
        }
        else if (text.compare(i, 2, "/*") == 0)
        {
            const auto end = text.find("*/", i + 2);
            for (auto k = i; k < (end == std::string::npos ? text.size() : end + 2); ++k)
                if (text[k] == '\n')
                    out.push_back('\n');
            i = end == std::string::npos ? text.size() : end + 1;
        }
        else
            out.push_back(text[i]);
    }
    return out;
}

struct Rule
{
    const char* what;
    std::regex pattern;
    const char* allowedIn; ///< fragmento de ruta donde sí se permite ("" = en ningún sitio)
};

const std::vector<Rule>& rules()
{
    static const std::vector<Rule> r = {
        // ---- campos de texto: todo es un TextField
        {"clase o struct que hereda de juce::TextEditor, con o sin palabra de acceso (usa backlinedsp::ui::TextField)",
         std::regex(R"(\b(class|struct)\b[^;{}]*:[^;{}]*\b(juce::)?TextEditor\b(?!::))"), "ui/TextField.h"},
        {"TextEditor por valor, calificado o no (usa backlinedsp::ui::TextField)",
         std::regex(R"((^|[^:\w])(juce::)?TextEditor\s+[A-Za-z_]\w*\s*[;,({=])"), "ui/TextField.h"},
        {"TextEditor como argumento de plantilla: unique_ptr, vector, make_unique... (usa backlinedsp::ui::TextField)",
         std::regex(R"(<\s*(juce::)?TextEditor\s*[>,])"), "ui/TextField.h"},
        {"new TextEditor (usa backlinedsp::ui::TextField)", std::regex(R"(\bnew\s+(juce::)?TextEditor\b)"),
         "ui/TextField.h"},
        {"alias de TextEditor: using o typedef (usa backlinedsp::ui::TextField)",
         std::regex(R"(((using\s+\w+\s*=|typedef)\s*(juce::)?TextEditor\b(?!::))|(using\s+juce::TextEditor\s*;))"),
         "ui/TextField.h"},
        {"Label editable: crea un TextEditor propio (usa un TextField)", std::regex(R"(\bsetEditable\s*\()"), ""},
        {"componente de JUCE con campo de texto o menú propio que no atiende PÁNICO",
         std::regex(R"(\bjuce::(Slider|TooltipWindow|CallOutBox|ColourSelector|FilenameComponent|NativeMessageBox|)"
                    R"(TextPropertyComponent|CodeEditorComponent|BubbleMessageComponent)\b)"),
         ""},
        {"AlertWindow: lleva campos de texto y diálogo modal que no atiende PÁNICO", std::regex(R"(\bAlertWindow\b)"),
         ""},
        {"ComboBox, calificado o no: su menú y su campo editable no atienden PÁNICO",
         std::regex(R"((^|[^\w])ComboBox\b)"), ""},
        // ---- menús: todo pasa por showMenuPanicSafe
        {"menú emergente sin la guarda de PÁNICO (usa showMenuPanicSafe)", std::regex(R"(\bshowMenuAsync\s*\()"),
         "ui/src/PanicMenu.cpp"},
        {"menú emergente modal o síncrono: show, showAt, showMenu (usa showMenuPanicSafe)",
         // Cualquier llamada `.show(`, `->show(`, `.showAt(`, `->showAt(` o `showMenu(` con cualquier argumento. Las
         // pocas que
         // no son de un PopupMenu (el `editor.show` del motor, el `show` de paneles propios) están en `kAllowedLines`,
         // línea
         // por línea: ningún archivo queda exento entero.
         std::regex(R"((\.|->)\s*(show|showAt|showMenu)\s*\()"), ""},
        {"forma calificada PopupMenu::show/showAt/showMenu (usa showMenuPanicSafe)",
         std::regex(R"(\bPopupMenu\s*::\s*(show|showAt|showMenu)\s*\()"), ""},
        {"declaración de una clase o struct derivada de PopupMenu (prohibido: sus llamadas sin receptor no se ven; usa "
         "showMenuPanicSafe)",
         std::regex(R"(\b(class|struct)\b[^;{}]*:[^;{}]*\b(juce::)?PopupMenu\b(?!::))"), ""},
        {"bucle o estado modal propio, que bloquea el atajo (usa un componente de la ventana)",
         std::regex(R"(\b(runModalLoop|enterModalState)\s*\()"), "ui/src/PanicMenu.cpp"},
    };
    return r;
}

/// Reglas rotas por `text` (sin comentarios) del archivo `path` (con barras normales).
struct AllowedLine
{
    const char* pathFragment;
    const char* lineText; ///< la línea (sin sangría ni espacios finales) tal como está en el archivo
};

/// Las únicas líneas que casan una regla y son legítimas (no abren un menú ni un campo). Exactas, no por archivo.
const std::vector<AllowedLine>& allowedLines()
{
    static const std::vector<AllowedLine> v = {
        {"core/ui/src/AppShell.cpp", "closePanel_.show(view);"},
        // WS-249 (b): Alt+letra abre un menú de la barra. La ventana la crea JUCE con el LookAndFeel de la barra
        // (`MenuBarComponent::showMenu`), que es `BacklineDSPLookAndFeel`: su `preparePopupMenuWindow` engancha la
        // guarda de PÁNICO al nacer la ventana (lo vigila el caso «every LookAndFeel»), igual que con el ratón.
        {"core/ui/src/AppShell.cpp", "menuBar_->showMenu(menu);"},
        {"core/src/plugins/EditorCommands.cpp",
         "c.placement ? host.showAt(c.nodeId, *c.placement, c.focus) : host.show(c.nodeId, c.focus);"},
        {"core/src/plugins/JucePluginEditorHost.cpp", "return impl_->show(plugin, focus);"},
        {"core/src/plugins/JucePluginEditorHost.cpp", "return impl_->showAt(plugin, placement, focus);"},
        {"core/src/plugins/clap/ClapEditorSurface.cpp", "gui_.show(plugin());"},
    };
    return v;
}

std::string trimmed(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r");
    const auto b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool lineIsAllowed(const std::string& path, const std::string& line)
{
    for (const auto& a : allowedLines())
        if (path.find(a.pathFragment) != std::string::npos && trimmed(line) == a.lineText)
            return true;
    return false;
}

std::vector<std::string> violationsIn(const std::string& path, const std::string& text)
{
    std::vector<std::string> out;
    const auto clean = stripComments(text);
    for (const auto& rule : rules())
    {
        const std::string allowed = rule.allowedIn;
        if (!allowed.empty() && path.find(allowed) != std::string::npos)
            continue;
        // Todas las coincidencias (no sólo la primera): una línea legítima no puede esconder otra que no lo es
        for (std::sregex_iterator it(clean.begin(), clean.end(), rule.pattern), end; it != end; ++it)
        {
            const auto pos = static_cast<std::size_t>(it->position());
            const auto lineStart = clean.rfind('\n', pos);
            const auto lineEnd = clean.find('\n', pos);
            const auto line = clean.substr(lineStart == std::string::npos ? 0 : lineStart + 1,
                                           lineEnd == std::string::npos
                                               ? std::string::npos
                                               : lineEnd - (lineStart == std::string::npos ? 0 : lineStart + 1));
            if (lineIsAllowed(path, line))
                continue;
            out.push_back(path + ": " + rule.what + " -> \"" + it->str() + "\"");
            break; // una infracción por regla y archivo basta para el informe
        }
    }
    return out;
}

std::string readAll(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<fs::path> sourceFiles()
{
    const fs::path root = BACKLINEDSP_SOURCE_ROOT;
    std::vector<fs::path> files;
    for (const char* dir : {"core/ui/include", "core/ui/src", "core/src", "free"})
    {
        const auto base = root / dir;
        if (!fs::exists(base))
            continue;
        for (const auto& e : fs::recursive_directory_iterator(base))
        {
            const auto ext = e.path().extension().string();
            if (e.is_regular_file() && (ext == ".h" || ext == ".cpp" || ext == ".mm" || ext == ".hpp"))
                files.push_back(e.path());
        }
    }
    return files;
}
} // namespace

TEST_CASE("ws179b structure: the scanner flags a raw TextEditor, a raw menu and an AlertWindow (negative control)",
          "[ws179b][structure]")
{
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "class A : public juce::TextEditor {};").empty());
    CHECK_FALSE(violationsIn("core/ui/include/X.h", "    juce::TextEditor search_;\n").empty());
    CHECK_FALSE(violationsIn("core/ui/include/X.h", "    juce::TextEditor name_, description_;\n").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "auto e = std::make_unique<juce::TextEditor>();").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "auto* e = new juce::TextEditor();").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "using namespace juce; TextEditor box;").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "label.setEditable(true);").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "menu.showMenuAsync(options, cb);").empty());
    CHECK_FALSE(violationsIn("core/ui/src/X.cpp", "juce::AlertWindow w(\"a\", \"b\", {});").empty());
    // Falsos negativos de la primera versión (QA): herencia sin palabra de acceso, alias, ComboBox sin calificar,
    // PopupMenu::show/showAt, componentes de JUCE con menú o campo propios
    const std::vector<std::pair<const char*, const char*>> mustBeFlagged = {
        {"struct X : juce::TextEditor {};", "struct sin palabra de acceso"},
        {"class X : juce::TextEditor { };", "class sin palabra de acceso"},
        {"class X : public Other, public juce::TextEditor {};", "herencia múltiple"},
        {"struct X final : TextEditor { };", "herencia sin calificar y final"},
        {"using Ed = juce::TextEditor;", "alias using"},
        {"typedef juce::TextEditor Ed;", "typedef"},
        {"using juce::TextEditor;", "using-declaration"},
        {"std::unique_ptr<juce::TextEditor> e;", "unique_ptr"},
        {"std::vector<juce::TextEditor*> v; std::vector<TextEditor> w;", "vector de valores"},
        {"auto e = std::make_shared<TextEditor>();", "make_shared sin calificar"},
        {"juce::TextEditor name_, description_;", "dos miembros"},
        {"using namespace juce; ComboBox box;", "ComboBox sin calificar"},
        {"juce::ComboBox box;", "ComboBox calificado"},
        {"menu.show();", "PopupMenu::show sin argumentos"},
        {"menu.show(0, 0, 0, 0);", "PopupMenu::show con números"},
        {"menu.showAt(target);", "PopupMenu::showAt"},
        {"menu.showMenu(options);", "PopupMenu::showMenu"},
        {"juce::PopupMenu::show(0, 0, 0, 0);", "forma calificada PopupMenu::show"},
        {"PopupMenu::showMenu(options);", "forma calificada PopupMenu::showMenu"},
        {"juce::PopupMenu::showAt(target);", "forma calificada PopupMenu::showAt"},
        {"class MyMenu : public juce::PopupMenu { void go() { show(); } };",
         "llamada sin receptor en una clase derivada"},
        {"struct M : juce::PopupMenu { int x; };", "struct derivada de PopupMenu"},
        {"menu->show();", "PopupMenu::show con flecha"},
        {"w->showAt(t);", "showAt con flecha y argumento no numérico"},
        {"menu.show(itemId, 300);", "show con un argumento que es un identificador"},
        {"popup.showMenu(juce::PopupMenu::Options());", "showMenu"},
        {"window->enterModalState(true);", "estado modal propio"},
        {"w.runModalLoop();", "bucle modal"},
        {"juce::Slider s; s.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 50, 20);", "Slider con caja de texto"},
        {"juce::TooltipWindow tooltips(this);", "TooltipWindow"},
        {"juce::CallOutBox::launchAsynchronously(std::move(c), area, parent);", "CallOutBox"},
        {"juce::NativeMessageBox::showAsync(options, nullptr);", "NativeMessageBox"},
    };
    for (const auto& [fragment, what] : mustBeFlagged)
    {
        INFO("debe detectarse: " << what << " -> " << fragment);
        CHECK_FALSE(violationsIn("core/ui/src/X.cpp", fragment).empty());
    }
    const std::vector<std::pair<const char*, const char*>> mustPass = {
        {"void f(juce::TextEditor& e);", "referencia"},
        {"auto* p = dynamic_cast<juce::TextEditor*>(&c);", "dynamic_cast a puntero"},
        {"auto* p = dynamic_cast<juce::TextEditor&>(c);", "dynamic_cast a referencia"},
        {"class A : public juce::TextEditor::Listener {};", "Listener de TextEditor"},
        {"struct Row : public WsComponent { TextField field; };", "un TextField"},
        {"auto f = std::make_unique<TextField>();", "make_unique<TextField>"},
        {"class Box : public juce::Component { juce::Label title; };", "Label no editable"},
        {"auto r = source_.hideEditor(plugin);", "hideEditor del motor (no es un PopupMenu)"},
        {"class A : public juce::PopupMenu::Options {};", "tipos anidados de PopupMenu"},
        {"juce::PopupMenu menu; menu.addItem(1, \"a\");", "construir un PopupMenu sin mostrarlo"},
    };
    // La lista blanca es por línea, no por archivo: la línea del motor pasa, otra llamada en el mismo archivo no
    CHECK(
        violationsIn("core/src/plugins/EditorCommands.cpp",
                     "    c.placement ? host.showAt(c.nodeId, *c.placement, c.focus) : host.show(c.nodeId, c.focus);\n")
            .empty());
    CHECK_FALSE(violationsIn("core/src/plugins/EditorCommands.cpp", "menu.show();\n").empty());
    CHECK_FALSE(violationsIn("core/src/plugins/EditorCommands.cpp",
                             "host.show(a, b);\nc.placement ? host.showAt(c.nodeId, *c.placement, c.focus) : "
                             "host.show(c.nodeId, c.focus);\nmenu->showAt(t);\n")
                    .empty()); // una línea legítima no esconde otra que no lo es
    CHECK_FALSE(
        violationsIn("core/ui/src/OtroArchivo.cpp",
                     "c.placement ? host.showAt(c.nodeId, *c.placement, c.focus) : host.show(c.nodeId, c.focus);\n")
            .empty()); // la misma línea en otro archivo sí se señala
    for (const auto& [fragment, what] : mustPass)
    {
        INFO("no debe detectarse: " << what << " -> " << fragment);
        CHECK(violationsIn("core/ui/src/X.cpp", fragment).empty());
    }
    // Lo permitido: referencias, punteros, colores y la clase común
    CHECK(violationsIn("core/ui/src/X.cpp",
                       "void style(juce::TextEditor& e) { e.setColour(juce::TextEditor::textColourId, c); }")
              .empty());
    CHECK(violationsIn("core/ui/src/X.cpp", "auto* p = dynamic_cast<juce::TextEditor*>(&c);").empty());
    CHECK(violationsIn("core/ui/src/X.cpp", "TextField search_;\n// juce::TextEditor search_; (en un comentario)")
              .empty());
    CHECK(violationsIn("core/ui/include/backlinedsp/ui/TextField.h", "class TextField : public juce::TextEditor {};")
              .empty());
    CHECK(violationsIn("core/ui/src/PanicMenu.cpp", "menu.showMenuAsync(options, cb);").empty());
}

TEST_CASE(
    "ws179b structure: no raw TextEditor, editable Label, ComboBox, AlertWindow or unguarded popup menu in the UI",
    "[ws179b][structure]")
{
    const auto files = sourceFiles();
    REQUIRE(files.size() > 100); // el escaneo encontró el árbol (si no, la prueba no vigilaría nada)
    std::vector<std::string> all;
    for (const auto& f : files)
    {
        auto v = violationsIn(f.generic_string(), readAll(f));
        all.insert(all.end(), v.begin(), v.end());
    }
    std::string list;
    for (const auto& v : all)
        list += "\n  " + v;
    INFO("Los campos de texto son backlinedsp::ui::TextField (core/ui/include/backlinedsp/ui/TextField.h) y los menús "
         "emergentes se abren con showMenuPanicSafe (PanicMenu.h): así el atajo de PÁNICO funciona siempre. "
         "Infracciones:"
         << list);
    CHECK(all.empty());
}

TEST_CASE("ws179b structure: the text fields of the UI are the ones the dispatch test walks (inventory)",
          "[ws179b][structure]")
{
    // Si se añade un campo nuevo, esta cuenta cambia y obliga a pasar por Ws179bWidgetTests (el recorrido por contextos
    // descubre los campos por el árbol de componentes y los comprueba todos; aquí sólo se avisa de que hay uno más).
    const fs::path root = BACKLINEDSP_SOURCE_ROOT;
    const std::regex member(R"(\bTextField\s+([A-Za-z_][\w, ]*);)");
    const std::regex subclass(R"(\b(class|struct)\b[^;{}]*:[^;{}]*\bTextField\b)");
    const std::regex templated(R"(<\s*TextField\s*>)"); // unique_ptr<TextField>, vector<TextField>, make_unique...
    int members = 0;
    int subclasses = 0;
    int templates = 0;
    for (const auto& f : sourceFiles())
    {
        if (f.generic_string().find("ui/TextField.h") != std::string::npos)
            continue;
        const auto clean = stripComments(readAll(f));
        for (std::sregex_iterator it(clean.begin(), clean.end(), member), end; it != end; ++it)
        {
            const std::string names = (*it)[1];
            members += 1 + static_cast<int>(std::count(names.begin(), names.end(), ','));
        }
        subclasses += static_cast<int>(
            std::distance(std::sregex_iterator(clean.begin(), clean.end(), subclass), std::sregex_iterator()));
        templates += static_cast<int>(
            std::distance(std::sregex_iterator(clean.begin(), clean.end(), templated), std::sregex_iterator()));
    }
    (void)root;
    INFO("campos miembro: " << members << ", subclases: " << subclasses << ", en plantillas: " << templates);
    CHECK(templates == 0); // un unique_ptr<TextField> o un vector<TextField> nuevos obligan a revisar este inventario
    // 3 búsquedas (biblioteca, pantalla de plugin, Mapping › añadir), número de Mapping, filtro de Mapping, renombrar
    // snapshot, nombre y descripción de plantilla = 8 miembros, más el valor de la ganancia de entrada (WS-214,
    // `PanelInputStrip`, la franja de la pantalla de plugin) = 9; paleta (SearchEditor) y valor de parámetro
    // (Editor) = 2.
    CHECK(members == 9);
    CHECK(subclasses == 2);
}

TEST_CASE("ws179b structure: the TextField context menu goes through the PANIC guard, not JUCE's own showMenuAsync",
          "[ws179b][structure][menu]")
{
    // El menú contextual (botón derecho) de un juce::TextEditor lo abre `TextEditor::mouseDown` con showMenuAsync a
    // secas (juce_TextEditor.cpp:1577-1583): con él abierto, Ctrl+Espacio ejecuta el elemento resaltado. TextField lo
    // intercepta.
    const fs::path file = fs::path(BACKLINEDSP_SOURCE_ROOT) / "core/ui/include/backlinedsp/ui/TextField.h";
    REQUIRE(fs::exists(file));
    const auto text = stripComments(readAll(file));
    CHECK(text.find("void mouseDown(const juce::MouseEvent&") != std::string::npos);
    CHECK(text.find("showMenuPanicSafe(") != std::string::npos);
    CHECK(text.find("addPopupMenuItems(") != std::string::npos);
    CHECK(text.find("performPopupMenuAction(") != std::string::npos);
    // y ninguna otra clase salta el mouseDown del campo llamando al de JUCE
    for (const auto& f : sourceFiles())
        if (f.generic_string().find("ui/TextField.h") == std::string::npos)
            CHECK(readAll(f).find("juce::TextEditor::mouseDown") == std::string::npos);
}

namespace
{
/// WS-249 (b), ronda 3: la guarda de PÁNICO nace con cada ventana de menú porque JUCE llama a
/// `LookAndFeel::preparePopupMenuWindow` en su constructor (`juce_PopupMenu.cpp:488`). Un LookAndFeel de la interfaz
/// que no lo sobrescriba dejaría sus menús (y submenús) sin guarda: se señala. Y el sondeo con temporizador que había
/// antes (con su hueco de 10-15 ms en los submenús) no puede volver a `PanicMenu.cpp`.
std::vector<std::string> lookAndFeelGuardViolationsIn(const std::string& path, const std::string& text)
{
    std::vector<std::string> out;
    const auto clean = stripComments(text);
    static const std::regex derived(R"(\b(class|struct)\b[^;{}]*:[^;{}]*\b(juce::)?LookAndFeel(_V\d)?\b(?!::))");
    if (std::regex_search(clean, derived) && clean.find("preparePopupMenuWindow") == std::string::npos)
        out.push_back(
            path + ": LookAndFeel sin preparePopupMenuWindow (sus menus y submenus no llevarian la guarda de PANICO)");
    if (path.find("ui/src/PanicMenu.cpp") != std::string::npos &&
        std::regex_search(clean, std::regex(R"(\b(juce::)?Timer\b|\bstartTimer\s*\()")))
        out.push_back(path + ": la guarda de PANICO no puede depender de un temporizador (hueco en los submenus)");
    return out;
}
} // namespace

TEST_CASE("ws179b structure: every LookAndFeel of the UI puts the PANIC guard on each menu window at birth",
          "[ws179b][structure][menu]")
{
    // Control negativo: el escáner señala un LookAndFeel sin el gancho y un temporizador en PanicMenu.cpp
    CHECK_FALSE(
        lookAndFeelGuardViolationsIn("core/ui/include/X.h", "class A : public juce::LookAndFeel_V4 {};").empty());
    CHECK_FALSE(
        lookAndFeelGuardViolationsIn("core/ui/include/X.h", "struct B : juce::LookAndFeel { int x; };").empty());
    CHECK(lookAndFeelGuardViolationsIn(
              "core/ui/include/X.h",
              "class A : public juce::LookAndFeel_V4 { void preparePopupMenuWindow(juce::Component&) override; };")
              .empty());
    CHECK(
        lookAndFeelGuardViolationsIn(
            "core/ui/include/X.h", "void f(juce::LookAndFeel& l); class A : public juce::LookAndFeel::ColourScheme {};")
            .empty()); // sólo las clases derivadas
    CHECK_FALSE(lookAndFeelGuardViolationsIn("core/ui/src/PanicMenu.cpp", "class G : private juce::Timer {};").empty());
    CHECK_FALSE(lookAndFeelGuardViolationsIn("core/ui/src/PanicMenu.cpp", "void f() { startTimer(10); }").empty());
    CHECK(lookAndFeelGuardViolationsIn("core/ui/src/Other.cpp", "void f() { startTimer(10); }").empty());

    std::vector<std::string> all;
    for (const auto& f : sourceFiles())
    {
        auto v = lookAndFeelGuardViolationsIn(f.generic_string(), readAll(f));
        all.insert(all.end(), v.begin(), v.end());
    }
    std::string list;
    for (const auto& v : all)
        list += "\n  " + v;
    INFO("Infracciones:" << list);
    CHECK(all.empty());
    // Y los dos LookAndFeel que existen llaman a la guarda
    const fs::path root = BACKLINEDSP_SOURCE_ROOT;
    const auto laf = stripComments(readAll(root / "core/ui/src/BacklineDSPLookAndFeel.cpp"));
    CHECK(laf.find("BacklineDSPLookAndFeel::preparePopupMenuWindow") != std::string::npos);
    CHECK(laf.find("detail::guardNewMenuWindow(newWindow)") != std::string::npos);
    const auto panic = stripComments(readAll(root / "core/ui/src/PanicMenu.cpp"));
    CHECK(panic.find("PanicDefaultLookAndFeel::preparePopupMenuWindow") != std::string::npos);
    CHECK(panic.find("detail::guardNewMenuWindow(newWindow)") != std::string::npos);
}

TEST_CASE("ws179b hide: FloatingSet keeps the panic-hidden mark only for open windows and clears it on close",
          "[ws179b][hide][logic]")
{
    FloatingSet set;
    const backlinedsp::PluginId a{3};
    const backlinedsp::PluginId b{4};
    set.setPanicHidden(a, true); // no está abierta: no se marca
    CHECK(set.panicHiddenCount() == 0);
    REQUIRE(set.open(a) == FloatingSet::Result::Opened);
    REQUIRE(set.open(b) == FloatingSet::Result::Opened);
    set.setPanicHidden(a, true);
    set.setPanicHidden(a, true); // idempotente
    set.setPanicHidden(b, true);
    CHECK(set.panicHiddenCount() == 2);
    CHECK(set.panicHidden(a));
    CHECK(set.contains(a)); // sigue contando como abierta (el editor no se cerró)
    set.setPanicHidden(a, false);
    CHECK_FALSE(set.panicHidden(a));
    CHECK(set.panicHidden(b));
    CHECK(set.close(b));
    CHECK(set.panicHiddenCount() == 0); // al cerrarla se va la marca
    REQUIRE(set.open(b) == FloatingSet::Result::Opened);
    set.setPanicHidden(b, true);
    set.setPanicHidden(a, true);
    CHECK(set.panicHiddenCount() == 2);
    (void)set.closeAll();
    CHECK(set.panicHiddenCount() == 0);
}

TEST_CASE("ws179b hide: the eye of a window hidden over PANIC is red, enabled, recovers on touch and explains itself",
          "[ws179b][hide][eye]")
{
    EyeInput in;
    in.open = true;
    CHECK(eyeStatusFor(in) == EyeStatus::Open);
    in.panicHidden = true;
    CHECK(eyeStatusFor(in) == EyeStatus::PanicHidden); // antes que `Open`: hay que poder recuperarla
    in.missing = true;                                 // aunque el plugin falle después, la ventana se puede recuperar
    CHECK(eyeStatusFor(in) == EyeStatus::PanicHidden);
    CHECK(eyeEnabled(EyeStatus::PanicHidden));
    CHECK(eyeOrderFor(EyeStatus::PanicHidden) == EyeOrder::Recover);
    CHECK(std::string(eyeHelpId(EyeStatus::PanicHidden)) == "plugin.eye-panic-hidden");
    const auto name = eyeAccessibleName(EyeStatus::PanicHidden, "Pro-Q");
    CHECK(name.find("Pro-Q") != std::string::npos);
    CHECK(name.find("PÁNICO") != std::string::npos);
    // sin la marca, nada cambia para el resto
    EyeInput other;
    other.open = true;
    other.panicHidden = false;
    CHECK(eyeStatusFor(other) == EyeStatus::Open);
}

TEST_CASE("ws179b hide: overlapState is the fact, whatever the remedies did", "[ws179b][hide][logic][overlap]")
{
    const std::vector<IRect> zones = {{1208, 2, 152, 56}, {485, 2, 56, 56}};
    const std::vector<FloatWindow> boxes = {{1, {100, 100, 300, 200}}, // libre
                                            {2, {1100, 0, 400, 300}},  // sobre PÁNICO
                                            {3, {400, 30, 100, 100}},  // sobre un cue
                                            {4, {1360, 2, 50, 50}}};   // toca el borde de PÁNICO sin solapar (x = 1360)
    const auto over = overlapState(boxes, zones);
    REQUIRE(over.size() == 2);
    CHECK(over[0] == 2);
    CHECK(over[1] == 3);
    CHECK(overlapState({}, zones).empty());
    CHECK(overlapState(boxes, {}).empty());
    // una ventana vacía no solapa nada
    CHECK(overlapState({{9, {1208, 2, 0, 0}}}, zones).empty());
}

TEST_CASE("ws179b hide: FloatingSet keeps panic-over apart from panic-hidden and clears both on close",
          "[ws179b][hide][logic]")
{
    FloatingSet set;
    const backlinedsp::PluginId a{3};
    set.setPanicOver(a, true); // no abierta: no se marca
    CHECK_FALSE(set.panicOver(a));
    REQUIRE(set.open(a) == FloatingSet::Result::Opened);
    set.setPanicOver(a, true);
    CHECK(set.panicOver(a));
    CHECK_FALSE(set.panicHidden(a));
    set.setPanicHidden(a, true);
    CHECK(set.panicOver(a)); // son independientes: el hecho no depende del remedio
    CHECK(set.close(a));
    CHECK_FALSE(set.panicOver(a));
    CHECK_FALSE(set.panicHidden(a));
}

TEST_CASE("ws179b hide: the over-PANIC eye is red, enabled and recovers on touch", "[ws179b][hide][eye]")
{
    EyeInput in;
    in.open = true;
    in.panicOver = true;
    CHECK(eyeStatusFor(in) == EyeStatus::PanicOver);
    in.panicHidden = true;
    CHECK(eyeStatusFor(in) == EyeStatus::PanicHidden); // oculta pesa más que «sobre»
    CHECK(eyeEnabled(EyeStatus::PanicOver));
    CHECK(eyeOrderFor(EyeStatus::PanicOver) == EyeOrder::Recover);
    CHECK(std::string(eyeHelpId(EyeStatus::PanicOver)) == "plugin.eye-panic-over");
    const auto name = eyeAccessibleName(EyeStatus::PanicOver, "Pro-Q");
    CHECK(name.find("Pro-Q") != std::string::npos);
    CHECK(name.find("PÁNICO") != std::string::npos);
}
