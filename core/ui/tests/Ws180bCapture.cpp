// WS-180 (b): láminas SIN ventana del módulo de plugin de la dirección A «Consola»: todos los estados (activo, bypass,
// sin editor, fallido, faltante, cargando, inactivo, salida silenciada, seleccionado, ojo abierto, ojo sobre PÁNICO u
// oculta, ventana abierta con el ojo fuera) y las siete miniaturas de trazo, en Normal y Táctil, oscuro y claro. Todo
// es offscreen: componentes sueltos pintados a una imagen de software; sin ventanas, sin dispositivos, sin editores,
// sin entrada simulada. Uso: backlinedsp-ws180b-capture <directorio-de-salida>. No es un test: se lanza a mano.

#include "backlinedsp/ui/PluginCard.h"
#include "backlinedsp/ui/RackView.h"
#include "backlinedsp/ui/ThemeTokens.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace backlinedsp;
using namespace backlinedsp::ui;

namespace
{
struct Entry
{
    std::string label;
    PluginCardModel model;
    bool open = false;
    int width = 0; // 0 = el ancho normal de la lámina
    bool compact = false;
};

PluginCardModel base(const char* name, PluginFamily family, CardState state = CardState::Active)
{
    PluginCardModel m;
    m.name = name;
    m.format = "VST3";
    m.vendor = "Acme";
    m.latencyMs = 0.6;
    m.state = state;
    m.family = family;
    m.eye = EyeStatus::Closed;
    return m;
}

std::vector<Entry> states()
{
    std::vector<Entry> out;
    out.push_back({"activo", base("Compresor voz", PluginFamily::Dynamics), false, 0});
    out.push_back({"bypass", base("EQ voz", PluginFamily::EqFilter, CardState::Bypass), false, 0});
    {
        auto m = base("Reverb plate", PluginFamily::Reverb);
        m.eye = EyeStatus::NoEditor;
        out.push_back({"sin editor (ojo atenuado)", m, false, 0});
    }
    {
        auto m = base("Plugin roto", PluginFamily::Other, CardState::Failed);
        m.eye = EyeStatus::Unavailable;
        out.push_back({"fallido", m, false, 0});
    }
    {
        auto m = base("Plugin ausente", PluginFamily::Other, CardState::Failed);
        m.eye = EyeStatus::Unavailable;
        m.missing = true;
        m.reason = "Falta el plugin";
        out.push_back({"faltante", m, false, 0});
    }
    {
        auto m = base("Delay largo", PluginFamily::DelayMod, CardState::Loading);
        m.eye = EyeStatus::Unavailable;
        out.push_back({"cargando", m, false, 0});
    }
    {
        auto m = base("Gate", PluginFamily::Dynamics, CardState::Inactive);
        m.eye = EyeStatus::Unavailable;
        m.reason = "L\xc3\xadmite de Free";
        out.push_back({"inactivo por limite de la edicion", m, false, 0});
    }
    out.push_back(
        {"salida silenciada (NaN)", base("De-esser", PluginFamily::Dynamics, CardState::Sanitized), false, 0});
    out.push_back({"seleccionado (mini-panel abierto, ambar)", base("EQ guitarra", PluginFamily::EqFilter), true, 0});
    {
        auto m = base("EQ bajo", PluginFamily::EqFilter);
        m.eye = EyeStatus::Open;
        m.floating = true;
        out.push_back({"ojo abierto (ambar)", m, false, 0});
    }
    {
        auto m = base("Compresor bajo", PluginFamily::Dynamics);
        m.eye = EyeStatus::PanicOver;
        m.floating = true;
        out.push_back({"ojo sobre PANICO (rojo)", m, false, 0});
    }
    {
        auto m = base("Reverb sala", PluginFamily::Reverb);
        m.eye = EyeStatus::PanicHidden;
        m.floating = true;
        out.push_back({"ventana oculta por tapar PANICO (rojo)", m, false, 0});
    }
    {
        auto m = base("Pro-Q 4", PluginFamily::EqFilter);
        m.eye = EyeStatus::Open;
        m.floating = true;
        out.push_back({"ventana abierta, sin sitio para el ojo (indicador)", m, false, 130});
    }
    {
        auto m = base("Nombre de plugin muy largo", PluginFamily::Utility);
        m.pinned = true;
        out.push_back({"fijado, familia sin dibujo (placa con iniciales)", m, false, 0});
    }
    return out;
}

std::vector<Entry> compacts()
{
    std::vector<Entry> out;
    const auto mk = [&](const char* label, PluginCardModel m)
    {
        Entry e;
        e.label = label;
        e.model = std::move(m);
        e.compact = true;
        out.push_back(std::move(e));
    };
    mk("activo", base("Compresor voz", PluginFamily::Dynamics));
    mk("bypass", base("EQ voz", PluginFamily::EqFilter, CardState::Bypass));
    {
        auto m = base("Reverb plate", PluginFamily::Reverb);
        m.eye = EyeStatus::NoEditor;
        mk("sin editor", m);
    }
    mk("fallido", base("Plugin roto", PluginFamily::Other, CardState::Failed));
    {
        auto m = base("Gate", PluginFamily::Dynamics, CardState::Inactive);
        m.eye = EyeStatus::Unavailable;
        mk("inactivo por el limite", m);
    }
    {
        auto m = base("EQ bajo", PluginFamily::EqFilter);
        m.eye = EyeStatus::Open;
        m.floating = true;
        mk("ojo abierto", m);
    }
    {
        auto m = base("Echo", PluginFamily::DelayMod);
        m.eye = EyeStatus::PanicOver;
        m.floating = true;
        mk("ojo sobre PANICO", m);
    }
    {
        auto m = base("Reverb sala", PluginFamily::Reverb);
        m.eye = EyeStatus::PanicHidden;
        m.floating = true;
        mk("ventana oculta por tapar PANICO", m);
    }
    mk("fijado, familia sin dibujo", base("Saturador", PluginFamily::Saturation));
    return out;
}

std::vector<Entry> families()
{
    std::vector<Entry> out;
    out.push_back({"EQ", base("Pro-Q 4", PluginFamily::EqFilter), false, 0});
    out.push_back({"compresor", base("Compresor", PluginFamily::Dynamics), false, 0});
    out.push_back({"gate", base("Gate", PluginFamily::Dynamics), false, 0});
    out.push_back({"de-esser", base("De-esser", PluginFamily::Dynamics), false, 0});
    out.push_back({"reverb", base("Reverb plate", PluginFamily::Reverb), false, 0});
    out.push_back({"delay", base("Echo", PluginFamily::DelayMod), false, 0});
    out.push_back({"otra familia: placa neutra", base("Saturador", PluginFamily::Saturation), false, 0});
    return out;
}

class Sheet : public juce::Component
{
public:
    Sheet(const std::vector<Entry>& entries, ThemeMode mode, Density density, int cardWidth, const juce::String& title)
        : mode_(mode), title_(title)
    {
        const auto m = layoutFor(density, TextScale::Normal);
        const auto tokens = tokensFor(mode);
        bg_ = juce::Colour(static_cast<juce::uint32>(tokens.surface));
        ink_ = juce::Colour(static_cast<juce::uint32>(tokens.fg2));
        titleInk_ = juce::Colour(static_cast<juce::uint32>(tokens.fg));
        const int cols = 3;
        const int labelH = 18;
        const int pad = 14;
        int x = pad, y = pad + 22, col = 0, rowH = 0;
        for (const auto& e : entries)
        {
            auto card = std::make_unique<PluginCard>();
            card->setStyle(mode, density, TextScale::Normal);
            card->setForm(e.compact ? CardForm::Compact : CardForm::Full);
            card->setModel(e.model);
            card->setOpen(e.open);
            const int w = e.width > 0 ? e.width : cardWidth;
            card->setBounds(x, y + labelH, w, e.compact ? m.cardCompact : m.cardFull);
            labels_.push_back({e.label, juce::Rectangle<int>(x, y, cardWidth, labelH)});
            addAndMakeVisible(*card);
            cards_.push_back(std::move(card));
            rowH = std::max(rowH, labelH + m.cardFull + 14);
            x += cardWidth + pad;
            if (++col == cols)
            {
                col = 0;
                x = pad;
                y += rowH;
                rowH = 0;
            }
        }
        const int rows = (static_cast<int>(entries.size()) + cols - 1) / cols;
        setSize(pad + cols * (cardWidth + pad), pad + 22 + rows * (labelH + m.cardFull + 14) + pad);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(bg_);
        g.setColour(titleInk_);
        g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
        g.drawText(title_, 14, 10, getWidth() - 28, 20, juce::Justification::centredLeft, false);
        g.setColour(ink_);
        g.setFont(juce::FontOptions(12.0f));
        for (const auto& l : labels_)
            g.drawText(juce::String::fromUTF8(l.text.c_str()), l.area, juce::Justification::centredLeft, false);
    }

private:
    struct Label
    {
        std::string text;
        juce::Rectangle<int> area;
    };
    ThemeMode mode_;
    juce::String title_;
    juce::Colour bg_, ink_, titleInk_;
    std::vector<std::unique_ptr<PluginCard>> cards_;
    std::vector<Label> labels_;
};

void save(juce::Component& c, const juce::File& file)
{
    juce::Image image(juce::Image::ARGB, c.getWidth(), c.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g(image);
        c.paintEntireComponent(g, true);
    }
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto stream = file.createOutputStream())
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(image, *stream);
    }
    std::cout << "guardado " << file.getFullPathName() << "\n";
}
} // namespace

// El Rack real (MockEngine, escenario demo) con un plugin en bypass, otro con la ventana flotante abierta (ojo ámbar) y
// otro sin editor (ojo atenuado): el módulo en su sitio, en las dos densidades y los dos temas.
void captureRack(const juce::File& out, Density density, ThemeMode mode, int width, int height)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    engine->setHasEditor(PluginId{4}, false);
    RackViewOptions options;
    options.density = density;
    options.theme = mode;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(width, height);
    rack.setVisible(true); // sin ventana: sólo la marca
    auto& floats = rack.floatingEditors();
    floats.setAreasOverride({{0, 0, 1920, 1040}}); // área virtual: nunca el escritorio real
    floats.setDisplayOverride(0);
    floats.setForegroundRequests(false);
    engine->update(0.1);
    engine->setBypass(PluginId{1}, true);
    (void)rack.toggleFloatingEditor(PluginId{3});
    engine->update(0.5);
    engine->update(1.7);
    for (int i = 0; i < rack.columnCount(); ++i)
        rack.column(i)->setMeters(engine->meters(rack.column(i)->channelId()));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
    const juce::String d = density == Density::Touch ? "touch" : "normal";
    const juce::String t = mode == ThemeMode::Light ? "light" : "dark";
    save(rack, out.getChildFile("rack-estados-" + d + "-" + juce::String(width) + "x" + juce::String(height) + "-" + t +
                                ".png"));
}

// Demostración de uso real: el Rack sobre MockEngine, con los mismos manejadores que un toque (celda de bypass y ojo):
// 1 antes, 2 tras pulsar la celda de bypass de «EQ voz», 3 tras tocar el ojo de «Gate», 4 tras deshacer las dos cosas.
void captureFlow(const juce::File& out, Density density)
{
    std::unique_ptr<MockEngine> engine;
    std::string error;
    if (!MockEngine::loadFile(BACKLINEDSP_RACK_FIXTURE, MockScenario::Demo, kReferenceLimits, engine, error))
    {
        std::cerr << "No se pudo cargar el fixture: " << error << "\n";
        std::exit(2);
    }
    RackViewOptions options;
    options.density = density;
    options.animate = false;
    RackView rack(*engine, options);
    rack.setPluginLibrary(engine.get());
    rack.setSize(1366, 768);
    rack.setVisible(true);
    auto& floats = rack.floatingEditors();
    floats.setAreasOverride({{0, 0, 1920, 1040}});
    floats.setDisplayOverride(0);
    floats.setForegroundRequests(false);
    engine->update(0.5);
    engine->update(1.7);
    const auto refresh = [&]
    {
        engine->update(0.1);
        for (int i = 0; i < rack.columnCount(); ++i)
            rack.column(i)->setMeters(engine->meters(rack.column(i)->channelId()));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    };
    const auto cardOf = [&](PluginId id) -> PluginCardView*
    {
        for (int i = 0; i < rack.columnCount(); ++i)
            if (auto* c = rack.column(i)->cards().cardFor(id))
                return c;
        return nullptr;
    };
    const juce::String d = density == Density::Touch ? "touch" : "normal";
    const auto name = [&](int n, const char* what)
    { return out.getChildFile("08-" + juce::String(n) + "-" + what + "-" + d + ".png"); };
    const auto state = [&](PluginId id) -> std::string
    {
        const auto* c = cardOf(id);
        if (c == nullptr)
            return "(sin tarjeta)";
        const auto& m = c->model();
        const char* st[] = {"Activo", "Bypass", "Cargando", "Fallido", "Silenciado", "Inactivo"};
        const char* eye[] = {"sin ojo",           "ojo cerrado",      "ojo abierto", "ojo sin editor",
                             "ojo no disponible", "ojo sobre PANICO", "ojo oculto"};
        return m.name + ": " + st[static_cast<int>(m.state)] + ", " + eye[static_cast<int>(m.eye)];
    };
    const auto tap = [&](juce::Component& c, juce::Point<int> pos)
    {
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&](bool down)
        {
            return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos.toFloat(),
                                    down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 1.0f, 0.0f,
                                    0.0f, 0.0f, 0.0f, &c, &c, now, pos.toFloat(), now, 1, false);
        };
        c.mouseDown(event(true));
        c.mouseUp(event(false));
    };
    std::cout << "== Flujo real (" << d << ", 1366x768, MockEngine): los mismos manejadores que un toque" << std::endl;
    refresh();
    std::cout << "1 antes:        " << state(PluginId{1}) << " | " << state(PluginId{3}) << std::endl;
    save(rack, name(1, "antes"));
    if (auto* c = cardOf(PluginId{1}))
        static_cast<IconButton&>(*c->getChildComponent(0)).onClick(); // la celda de bypass
    refresh();
    std::cout << "2 celda ON/BYP: " << state(PluginId{1}) << " (se pulso la celda de bypass del primer plugin)"
              << std::endl;
    save(rack, name(2, "bypass"));
    if (auto* c = cardOf(PluginId{3}))
        c->eyeButton().onClick(); // el ojo
    refresh();
    std::cout << "3 ojo:          " << state(PluginId{3}) << "; ventanas flotantes=" << rack.floatingCount()
              << std::endl;
    save(rack, name(3, "ojo-abierto"));
    if (auto* c = cardOf(PluginId{3}))
        c->eyeButton().onClick();
    if (auto* c = cardOf(PluginId{1}))
        static_cast<IconButton&>(*c->getChildComponent(0)).onClick();
    refresh();
    std::cout << "4 deshacer:     " << state(PluginId{1}) << " | " << state(PluginId{3})
              << "; ventanas flotantes=" << rack.floatingCount() << " (igual que el paso 1)" << std::endl;
    save(rack, name(4, "despues"));
    // Gestos de la tarjeta: un toque en el nombre despliega el mini-panel; en la identidad abre la pantalla
    if (auto* c = cardOf(PluginId{1}))
    {
        const auto l = c->layout();
        tap(*c, {l.text.getX() + l.text.getWidth() / 2, c->getHeight() / 2});
        refresh();
        std::cout << "5 toque en el NOMBRE (x=" << l.text.getCentre().x << "): mini-panel visible="
                  << (rack.column(0)->cards().panel() != nullptr && rack.column(0)->cards().panel()->isVisible())
                  << ", pantalla de plugin=" << rack.pluginScreenVisible() << std::endl;
        save(rack, name(5, "nombre-minipanel"));
        if (auto* again = cardOf(PluginId{1}))
        {
            const auto li = again->layout();
            tap(*again, li.identity.getCentre());
            refresh();
            std::cout << "6 toque en la IDENTIDAD (x=" << li.identity.getCentre().x
                      << "): pantalla de plugin=" << rack.pluginScreenVisible() << std::endl;
            save(rack, name(6, "identidad-pantalla"));
        }
    }
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2)
    {
        std::cerr << "uso: backlinedsp-ws180b-capture <directorio-de-salida>\n";
        return 2;
    }
    const juce::File out(argv[1]);
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
        {
            const juce::String d = density == Density::Touch ? "touch" : "normal";
            const juce::String t = mode == ThemeMode::Light ? "light" : "dark";
            // Ancho de tarjeta de un Rack de 5 tiras a 1366 px: 219 (Normal) y 202 (Táctil) en el Rack real; en la
            // lámina, algo más para que las leyendas se lean.
            const int w = density == Density::Touch ? 262 : 252;
            Sheet states_(states(), mode, density, w, "Estados del modulo de plugin (" + d + ", " + t + ")");
            save(states_, out.getChildFile("estados-" + d + "-" + t + ".png"));
            Sheet families_(families(), mode, density, w, "Miniaturas de trazo por familia (" + d + ", " + t + ")");
            save(families_, out.getChildFile("familias-" + d + "-" + t + ".png"));
            Sheet compact_(compacts(), mode, density, w,
                           "Forma compacta (5+ plugins por tira en Normal a 1366, 4+ en Tactil) (" + d + ", " + t +
                               ")");
            save(compact_, out.getChildFile("compactas-" + d + "-" + t + ".png"));
        }
    for (const auto density : {Density::Normal, Density::Touch})
        for (const auto mode : {ThemeMode::Dark, ThemeMode::Light})
            captureRack(out, density, mode, 1366, 768);
    for (const auto density : {Density::Normal, Density::Touch})
        captureFlow(out, density);
    return 0;
}
