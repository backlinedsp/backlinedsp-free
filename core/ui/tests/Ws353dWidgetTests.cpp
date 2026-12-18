// WS-353 (parte d): el enchufe de la interfaz admite entradas de la barra de menús aportadas por una extensión
// (`MenuContribution`). Una extensión FALSA (core/ui no sabe qué función es) aporta entradas en cada estado: Available,
// Locked (con y sin `readOnlyWhenLocked`) y Hidden. Sin ninguna extensión los menús son idénticos a los de siempre (la
// edición Free no muestra ninguna entrada nueva). Se comprueba la lista de menús (`buildMenus` por la shell), el
// registro, la traducción a `PopupMenu` (también con la barra nativa de macOS, que lleva una acción por entrada) y el
// idioma. Nada abre ventanas, dispositivos ni simula entrada. Nombres de TEST_CASE sólo ASCII; etiqueta [ws353d].

#include "ExtTestSupport.h"
#include "backlinedsp/ui/AppMenu.h"
#include "backlinedsp/ui/AppShell.h"
#include "backlinedsp/ui/extension/ExtensionRegistry.h"
#include "backlinedsp/ui/rack/MockEngine.h"
#include "backlinedsp/ui/rack/SessionLogic.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct JuceFixture
{
    juce::ScopedJuceInitialiser_GUI init;
};

class MenuExtension final : public ext::UiExtension
{
public:
    MenuExtension(std::string extensionId, std::vector<ext::MenuContribution> entries)
        : id_(std::move(extensionId)), entries_(std::move(entries))
    {
        for (auto& entry : entries_)
            entry.run = [this, id = entry.id](ext::ExtensionContext&) { ran.push_back(id); };
    }
    [[nodiscard]] std::string_view id() const noexcept override
    {
        return id_;
    }
    [[nodiscard]] ext::Availability availability() const noexcept override
    {
        return state;
    }
    [[nodiscard]] ext::LockInfo lockInfo() const override
    {
        ext::LockInfo lock;
        lock.title = "Función de prueba";
        lock.reason = "Esta instalación no tiene licencia.";
        lock.badge = "Pro";
        return lock;
    }
    std::vector<ext::MenuContribution> menuEntries() override
    {
        auto out = entries_;
        if (!suffix.empty())
            for (auto& entry : out)
                entry.title += suffix;
        return out;
    }
    ext::Availability state = ext::Availability::Available;
    std::string suffix;
    std::vector<std::string> ran;

private:
    std::string id_;
    std::vector<ext::MenuContribution> entries_;
};

ext::MenuContribution entryOf(std::string id, std::string title, ext::MenuTarget menu = ext::MenuTarget::View)
{
    ext::MenuContribution c;
    c.id = std::move(id);
    c.title = std::move(title);
    c.menu = menu;
    return c;
}

struct ShellRig
{
    explicit ShellRig(ext::UiExtensions extensions = {})
    {
        std::string error;
        REQUIRE(MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, EditionLimits::unlimited(), engine,
                                     error));
        AppShellOptions o;
        o.animate = false;
        o.autoRefresh = false;
        o.extensions = std::move(extensions);
        shell = std::make_unique<AppShell>(*engine, o);
        shell->setSize(1366, 900);
        shell->setTextFocusProbe([] { return false; });
        shell->setVisible(true);
        shell->refresh(1000);
    }
    [[nodiscard]] std::vector<MenuSpec> menus() const
    {
        return shell->menuModel().provider();
    }
    std::unique_ptr<MockEngine> engine;
    std::unique_ptr<AppShell> shell;
};

/// Los menús sin el grupo aportado (las `count` entradas del final) del menú `index`, para compararlos con los de
/// siempre.
std::vector<MenuSpec> withoutContributed(std::vector<MenuSpec> menus, std::size_t index, std::size_t count)
{
    auto& items = menus[index].items;
    items.resize(items.size() - count);
    return menus;
}

const MenuItem* findItem(const std::vector<MenuSpec>& menus, const std::string& id)
{
    for (const auto& menu : menus)
        for (const auto& item : menu.items)
            if (item.command == MenuCommand::Extension && item.argument == id)
                return &item;
    return nullptr;
}
} // namespace

TEST_CASE_METHOD(JuceFixture, "ws353d menu: without extensions the menus are the same as ever", "[ws353d][widget]")
{
    ShellRig none;
    const auto base = none.menus();
    for (const auto& menu : base)
        for (const auto& item : menu.items)
            CHECK(item.command != MenuCommand::Extension);
    // Una extensión sin entradas de menú tampoco cambia nada.
    auto quiet = std::make_shared<MenuExtension>("ws353d.quiet", std::vector<ext::MenuContribution>{});
    ShellRig withQuiet({quiet});
    CHECK(withQuiet.menus() == base);
    // Ni una con todas sus entradas ocultas.
    auto hidden = std::make_shared<MenuExtension>("ws353d.hidden", std::vector{entryOf("ws353d.h", "Oculta")});
    hidden->state = ext::Availability::Hidden;
    ShellRig withHidden({hidden});
    CHECK(withHidden.menus() == base);
    // Y la lógica pura, sin shell, da lo mismo con la lista vacía.
    const auto direct = buildMenus(none.engine->state(), true, KeyMap::defaults(), MenuExtras{});
    CHECK(direct.size() == 4);
}

TEST_CASE_METHOD(JuceFixture,
                 "ws353d menu: an available entry goes at the end of its menu without a separator and runs",
                 "[ws353d][widget]")
{
    ShellRig none;
    const auto base = none.menus();
    auto extension = std::make_shared<MenuExtension>("ws353d.ext", std::vector{entryOf("ws353d.open", "Prueba...")});
    ShellRig rig({extension});
    const auto menus = rig.menus();
    REQUIRE(menus.size() == 4);
    // Sólo cambia el menú Ver: la entrada, al final; el resto, idéntico.
    CHECK(withoutContributed(menus, 1, 1) == base);
    const auto& view = menus[1].items;
    REQUIRE(view.size() >= 2);
    CHECK_FALSE(view[view.size() - 2].separator); // sin separador, como en la maqueta
    const auto* item = findItem(menus, "ws353d.open");
    REQUIRE(item != nullptr);
    CHECK(item == &view.back());
    CHECK(item->label == "Prueba...");
    CHECK(item->enabled);
    CHECK_FALSE(item->dimmed);
    // Elegirla en la barra ejecuta la contribución con el contexto de la shell.
    rig.shell->menuModel().onCommand(MenuCommand::Extension, "ws353d.open");
    REQUIRE(extension->ran.size() == 1);
    CHECK(extension->ran[0] == "ws353d.open");
    // Un id desconocido no hace nada.
    rig.shell->menuModel().onCommand(MenuCommand::Extension, "ws353d.nope");
    CHECK(extension->ran.size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: entries go to the menu they ask for", "[ws353d][widget]")
{
    auto extension = std::make_shared<MenuExtension>(
        "ws353d.ext", std::vector{entryOf("ws353d.file", "En Archivo", ext::MenuTarget::File),
                                  entryOf("ws353d.audio", "En Audio", ext::MenuTarget::Audio),
                                  entryOf("ws353d.help", "En Ayuda", ext::MenuTarget::Help)});
    ShellRig rig({extension});
    const auto menus = rig.menus();
    CHECK(menus[0].items.back().argument == "ws353d.file");
    CHECK(menus[2].items.back().argument == "ws353d.audio");
    CHECK(menus[3].items.back().argument == "ws353d.help");
    for (const auto& item : menus[1].items)
        CHECK(item.command != MenuCommand::Extension);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: the order is the registration order and stable", "[ws353d][widget]")
{
    auto first = std::make_shared<MenuExtension>("ws353d.first",
                                                 std::vector{entryOf("ws353d.a", "A"), entryOf("ws353d.b", "B")});
    auto second = std::make_shared<MenuExtension>("ws353d.second", std::vector{entryOf("ws353d.c", "C")});
    ShellRig rig({first, second});
    const auto ids = [&]
    {
        std::vector<std::string> out;
        const auto menus = rig.menus();
        for (const auto& item : menus[1].items)
            if (item.command == MenuCommand::Extension)
                out.push_back(item.argument);
        return out;
    };
    const std::vector<std::string> expected{"ws353d.a", "ws353d.b", "ws353d.c"};
    CHECK(ids() == expected);
    CHECK(ids() == expected); // se pregunta cada vez que se abre un menú: mismo resultado
    // Un id repetido entre extensiones se rechaza, se queda el primero y se anota una sola vez.
    auto dup = std::make_shared<MenuExtension>("ws353d.dup", std::vector{entryOf("ws353d.a", "Repetida")});
    ShellRig rig2({first, dup});
    (void)rig2.menus();
    (void)rig2.menus();
    CHECK(rig2.shell->rack().extensions().rejected().size() == 1);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: a locked entry is dimmed, badged and explains instead of running",
                 "[ws353d][widget]")
{
    auto extension = std::make_shared<MenuExtension>("ws353d.ext", std::vector{entryOf("ws353d.open", "Bloqueada...")});
    extension->state = ext::Availability::Locked;
    ShellRig rig({extension});
    const auto lockedMenus = rig.menus();
    const auto* item = findItem(lockedMenus, "ws353d.open");
    REQUIRE(item != nullptr);
    CHECK(item->dimmed);
    CHECK(item->enabled); // elegible: lleva a la explicación, como la paleta
    CHECK(item->shortcut == "Pro");

    // Elegirla no ejecuta nada y enseña la explicación del bloqueo.
    testing::NullExtensionContext context(rig.engine.get());
    ext::ExtensionRegistry registry({extension});
    CHECK(registry.runMenuEntry("ws353d.open", context));
    CHECK(extension->ran.empty());
    REQUIRE(context.notices.size() == 1);
    CHECK(context.notices[0] == "Función de prueba. Esta instalación no tiene licencia.");

    // Con `readOnlyWhenLocked` se ejecuta igual.
    auto readOnly = entryOf("ws353d.ro", "Sólo lectura...");
    readOnly.readOnlyWhenLocked = true;
    auto second = std::make_shared<MenuExtension>("ws353d.second", std::vector{readOnly});
    second->state = ext::Availability::Locked;
    ext::ExtensionRegistry registry2({second});
    testing::NullExtensionContext context2(rig.engine.get());
    CHECK(registry2.runMenuEntry("ws353d.ro", context2));
    CHECK(second->ran.size() == 1);
    CHECK(context2.notices.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: no link and SHOW disable an entry with the usual reason",
                 "[ws353d][widget]")
{
    ShellRig rig;
    auto state = rig.engine->state();
    MenuExtras extras;
    ExtensionMenuEntry entry;
    entry.id = "ws353d.x";
    entry.title = "X";
    entry.needsLink = true;
    entry.allowedInShow = false;
    extras.extensionEntries = {entry};
    const auto keys = KeyMap::defaults();

    const auto live = buildMenus(state, true, keys, extras);
    CHECK(findItem(live, "ws353d.x")->enabled);
    const auto offline = buildMenus(state, false, keys, extras);
    CHECK_FALSE(findItem(offline, "ws353d.x")->enabled);
    CHECK_FALSE(findItem(offline, "ws353d.x")->shortcut.empty());
    state.showMode = true;
    const auto show = buildMenus(state, true, keys, extras);
    CHECK_FALSE(findItem(show, "ws353d.x")->enabled);
    CHECK(findItem(show, "ws353d.x")->shortcut == menuShowReason());
    // Si SHOW la permite, sigue activa.
    extras.extensionEntries[0].allowedInShow = true;
    CHECK(findItem(buildMenus(state, true, keys, extras), "ws353d.x")->enabled);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: the title is asked again each time the menus are built", "[ws353d][widget]")
{
    auto extension = std::make_shared<MenuExtension>("ws353d.ext", std::vector{entryOf("ws353d.open", "Revision")});
    ShellRig rig({extension});
    CHECK(findItem(rig.menus(), "ws353d.open")->label == "Revision");
    extension->suffix = " (en)"; // la extensión devuelve otro título la próxima vez que se le pregunta
    CHECK(findItem(rig.menus(), "ws353d.open")->label == "Revision (en)");
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: the popup carries the entry, dimmed or not, and the native bar an action",
                 "[ws353d][widget]")
{
    auto live = std::make_shared<MenuExtension>("ws353d.live", std::vector{entryOf("ws353d.open", "Prueba...")});
    auto locked = std::make_shared<MenuExtension>("ws353d.locked", std::vector{entryOf("ws353d.lock", "Bloqueada...")});
    locked->state = ext::Availability::Locked;
    ShellRig rig({live, locked});
    auto& model = rig.shell->menuModel();
    for (const bool native : {false, true})
    {
        model.setNative(native);
        auto popup = model.getMenuForIndex(1, "Ver");
        bool seenLive = false;
        bool seenLocked = false;
        juce::PopupMenu::MenuItemIterator it(popup);
        while (it.next())
        {
            auto& item = it.getItem();
            if (item.text == "Prueba...")
            {
                seenLive = true;
                CHECK(item.isEnabled);
                CHECK(item.colour == juce::Colour());
                CHECK(static_cast<bool>(item.action) == native); // sólo la barra nativa lleva acción propia
                if (native)
                {
                    model.onCommand = [&](MenuCommand command, const std::string& argument)
                    {
                        if (command == MenuCommand::Extension)
                            live->ran.push_back(argument);
                    };
                    item.action();
                    REQUIRE(live->ran.size() == 1);
                    CHECK(live->ran[0] == "ws353d.open");
                    live->ran.clear();
                }
            }
            else if (item.text == "Bloqueada...")
            {
                seenLocked = true;
                CHECK(item.isEnabled);
                CHECK(item.colour != juce::Colour()); // atenuada
                CHECK(item.shortcutKeyDescription == "Pro");
            }
        }
        CHECK(seenLive);
        CHECK(seenLocked);
    }
}

TEST_CASE_METHOD(JuceFixture,
                 "ws353d menu: an active entry shows its own badge and a locked one prefers it to the lock badge",
                 "[ws353d][widget]")
{
    auto badged = entryOf("ws353d.badged", "Con rotulo...");
    badged.badge = "Pro";
    auto plain = entryOf("ws353d.plain", "Sin rotulo...");
    auto live = std::make_shared<MenuExtension>("ws353d.live", std::vector{badged, plain});
    auto ownBadge = entryOf("ws353d.own", "Rotulo propio...");
    ownBadge.badge = "Beta";
    auto locked = std::make_shared<MenuExtension>("ws353d.locked", std::vector{ownBadge});
    locked->state = ext::Availability::Locked;
    ShellRig rig({live, locked});
    const auto menus = rig.menus();
    CHECK(findItem(menus, "ws353d.badged")->shortcut == "Pro");
    CHECK(findItem(menus, "ws353d.badged")->enabled);
    CHECK_FALSE(findItem(menus, "ws353d.badged")->dimmed);
    CHECK(findItem(menus, "ws353d.plain")->shortcut.empty());
    CHECK(findItem(menus, "ws353d.own")->shortcut == "Beta"); // el de la entrada manda sobre el de LockInfo ("Pro")
    CHECK(findItem(menus, "ws353d.own")->dimmed);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: a locked entry honours needsLink and allowedInShow like the palette",
                 "[ws353d][widget]")
{
    ShellRig rig;
    auto state = rig.engine->state();
    const auto keys = KeyMap::defaults();
    MenuExtras extras;
    ExtensionMenuEntry entry;
    entry.id = "ws353d.x";
    entry.title = "X";
    entry.locked = true;
    entry.badge = "Pro";
    entry.needsLink = true;
    entry.allowedInShow = false;
    extras.extensionEntries = {entry};

    const auto live = buildMenus(state, true, keys, extras);
    CHECK(findItem(live, "ws353d.x")->enabled);
    CHECK(findItem(live, "ws353d.x")->dimmed);
    const auto offline = buildMenus(state, false, keys, extras);
    CHECK_FALSE(findItem(offline, "ws353d.x")->enabled);
    CHECK_FALSE(findItem(offline, "ws353d.x")->dimmed);
    state.showMode = true;
    const auto show = buildMenus(state, true, keys, extras);
    CHECK_FALSE(findItem(show, "ws353d.x")->enabled);
    CHECK(findItem(show, "ws353d.x")->shortcut == menuShowReason());
    // Una entrada que no necesita enlace ni se limita en SHOW sigue elegible estando bloqueada.
    extras.extensionEntries[0].needsLink = false;
    extras.extensionEntries[0].allowedInShow = true;
    CHECK(findItem(buildMenus(state, false, keys, extras), "ws353d.x")->enabled);
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: a menu target out of range is rejected once and never offered",
                 "[ws353d][widget]")
{
    auto bad = entryOf("ws353d.bad", "Mala", static_cast<ext::MenuTarget>(9));
    auto good = entryOf("ws353d.good", "Buena");
    auto extension = std::make_shared<MenuExtension>("ws353d.ext", std::vector{bad, good});
    ShellRig rig({extension});
    for (int i = 0; i < 3; ++i)
    {
        const auto menus = rig.menus();
        CHECK(findItem(menus, "ws353d.bad") == nullptr);
        CHECK(findItem(menus, "ws353d.good") != nullptr);
    }
    CHECK(rig.shell->rack().extensions().rejected().size() == 1);
    rig.shell->menuModel().onCommand(MenuCommand::Extension, "ws353d.bad");
    CHECK(extension->ran.empty());
}

TEST_CASE_METHOD(JuceFixture, "ws353d menu: choosing a locked entry through the shell explains and does not run",
                 "[ws353d][widget]")
{
    auto extension = std::make_shared<MenuExtension>("ws353d.ext", std::vector{entryOf("ws353d.open", "Bloqueada...")});
    extension->state = ext::Availability::Locked;
    ShellRig rig({extension});
    REQUIRE_FALSE(rig.shell->noticeVisible());
    rig.shell->menuModel().onCommand(MenuCommand::Extension, "ws353d.open");
    CHECK(extension->ran.empty());
    CHECK(rig.shell->noticeVisible());
    CHECK(rig.shell->noticeText().contains("Esta instalación no tiene licencia."));
}

// ---- demostración (08-funcionamiento): se ejecuta a mano con "[.][ws353ddemo]" y no cuenta como test
// -----------------

TEST_CASE_METHOD(JuceFixture, "ws353d demo: the menus with and without a test extension", "[.][ws353ddemo]")
{
    const auto dump = [](const char* title, const std::vector<MenuSpec>& menus)
    {
        std::printf("== %s\n", title);
        for (const auto& menu : menus)
        {
            std::printf("[%s]\n", menu.title.c_str());
            for (const auto& item : menu.items)
            {
                if (item.separator)
                {
                    std::printf("   ------\n");
                    continue;
                }
                std::printf("   %-34s %-20s %s%s\n", item.label.c_str(), item.shortcut.c_str(),
                            item.enabled ? "" : "(atenuada, no elegible) ", item.dimmed ? "(atenuada, elegible)" : "");
            }
        }
    };
    ShellRig none;
    dump("Sin extensiones (Free)", none.menus());
    auto live = std::make_shared<MenuExtension>("demo.live", std::vector{entryOf("demo.open", "Entrada de prueba...")});
    auto locked =
        std::make_shared<MenuExtension>("demo.locked", std::vector{entryOf("demo.lock", "Entrada bloqueada...")});
    locked->state = ext::Availability::Locked;
    ShellRig both({live, locked});
    dump("Con dos extensiones de prueba (una disponible, una bloqueada)", both.menus());
    both.shell->menuModel().onCommand(MenuCommand::Extension, "demo.open");
    std::printf("Elegir «Entrada de prueba...» ejecuta la contribución: %zu vez\n", live->ran.size());
    both.shell->menuModel().onCommand(MenuCommand::Extension, "demo.lock");
    std::printf("Elegir «Entrada bloqueada...» no la ejecuta: %zu veces (enseña el aviso de bloqueo)\n",
                locked->ran.size());
}
