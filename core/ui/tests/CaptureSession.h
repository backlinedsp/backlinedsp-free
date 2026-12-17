#pragma once

// WS-333 (parte a): sesión de ejemplo EN INGLÉS propia de las capturas. Los arneses de captura montan el MockEngine con
// el fixture común (`core/tests/fixtures/session-v1-example.backline`, que comparten cientos de tests y no se toca) o
// con sesiones que inventan ellos, todo en español. Con el idioma de captura inglés (`BACKLINEDSP_TEST_LANG=en`) este
// apoyo traduce, sobre la sesión ya cargada y antes de construir el motor simulado, los nombres de ejemplo (sesión,
// canales, plugins de ejemplo y cues) al vocabulario real de escenario. Sin la variable (español) no cambia NADA: el
// motor se construye con la sesión tal cual, y las capturas salen píxel a píxel como antes.
//
// Sólo datos del arnés: nada de texto de la interfaz (sale del catálogo con `tr`) ni de lo que imita a un plugin o a un
// driver (eso va en CaptureSource.h). La lista completa español -> inglés es la de
// las tablas de este archivo.

#include "CaptureSamples.h"
#include "backlinedsp/session/SessionIo.h"
#include "backlinedsp/ui/rack/MockEngine.h"

#include <cstddef>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>

namespace backlinedsp::ui::capture_lang
{
/// Traducción de un nombre de ejemplo (canal, plugin, cue, sesión) al inglés; el que no figura queda igual.
inline std::string englishSampleName(const std::string& es)
{
    struct Pair
    {
        const char* es;
        const char* en;
    };
    static const Pair kNames[] = {
        // sesión
        {"Bar La Ruta - viernes", "The Anchor - Friday"},
        // canales (fixture, escenario Demo y arneses con sesión propia)
        {"Voz principal", "Lead Vox"},
        {"Voz 2", "Vox 2"},
        {"Voz", "Lead Vox"},
        {"Coro", "BGV"},
        {"Bajo DI", "Bass DI"},
        {"Bajo", "Bass"},
        {"Bus FX", "FX Bus"},
        {"Ambiente", "Room Mic"},
        {"Efectos", "Effects"},
        {"Vacio", "Spare"},
        {"Bombo", "Kick"},
        {"Caja", "Snare"},
        {"Bater\xC3\xAD"
         "a",
         "Drums"},
        {"Sala", "Room"},
        {"Percusi\xC3\xB3n", "Percussion"},
        {"Guitarra acust. izq.", "Acoustic guitar left"}, // 20 letras, como en español
        {"Guitarra L", "Gtr L"},
        {"Guitarra", "Gtr"},
        {"Teclas", "Keys"},
        {"A\xC3\xA9reos", "OH"},
        {"Tromp", "Trpt"},
        // plugins de ejemplo (la etiqueta del slot; los nombres de los plugins reales del fixture no se tocan)
        {"EQ voz", "Vox EQ"},
        {"Din\xC3\xA1mica voz", "Vox Comp"},
        {"Comp voz", "Vox Comp"},
        {"Comp bajo", "DI Comp"},
        {"EQ bajo", "Bass EQ"},
        {"Comp bater\xC3\xAD"
         "a",
         "Drum Comp"},
        {"Comp bombo", "Kick Comp"},
        {"Limitador", "Limiter"},
        {"Plugin nuevo", "New plugin"},
        {"EQ param\xC3\xA9trico lineal de fase con un nombre larg\xC3\xAD"
         "simo",
         "Linear-phase parametric EQ with a very long name"},
        // cues
        {"Canci\xC3\xB3n 1 - balada", "Song 1 - ballad"},
        {"Canci\xC3\xB3n 2 - rock", "Song 2 - rock"},
        {"Canci\xC3\xB3n 3 - cierre", "Song 3 - closer"},
        {"Segundo tema", "Second song"},
        {"Balada final", "Final ballad"},
        {"Bis", "Encore"},
    };
    for (const auto& p : kNames)
        if (es == p.es)
            return p.en;
    constexpr std::string_view kCanal = "Canal ";
    if (es.rfind(kCanal.data(), 0) == 0) // «Canal 7» de las sesiones grandes
        return "Channel " + es.substr(kCanal.size());
    return es;
}

/// Con el inglés de captura, traduce los nombres de ejemplo de `session`; en español no hace nada.
inline void localizeSession(backlinedsp::SessionModel& session)
{
    if (backlinedsp::i18n::language() != "en")
        return;
    session.name = englishSampleName(session.name);
    for (auto& ch : session.channels)
        ch.name = englishSampleName(ch.name);
    for (auto& p : session.plugins)
    {
        // Los plugins de la demo se llaman como su etiqueta (`ref.name == label`); los reales del fixture («Pro-Q 4»,
        // «TDR Nova») conservan su nombre.
        const bool sameName = p.ref.name == p.label;
        p.label = englishSampleName(p.label);
        if (sameName)
            p.ref.name = p.label;
    }
    for (auto& sn : session.snapshots)
        sn.name = englishSampleName(sn.name);
}

/// Un nombre de ejemplo que el arnés da después de construir el motor (cues, grupos nuevos): el mismo del idioma de
/// captura (español sin variable).
inline std::string sampleName(const char* es)
{
    return backlinedsp::i18n::language() == "en" ? englishSampleName(es) : std::string(es);
}

/// Como `MockEngine::loadFile`, pero con la sesión localizada al idioma de captura.
inline bool loadMockEngine(const std::filesystem::path& file, backlinedsp::ui::MockScenario scenario,
                           backlinedsp::EditionLimits limits, std::unique_ptr<backlinedsp::ui::MockEngine>& out,
                           std::string& error)
{
    auto result = backlinedsp::loadSessionFile(file);
    if (!result.session)
    {
        error = "No se pudo cargar " + file.string();
        for (const auto& issue : result.issues)
            if (issue.severity == backlinedsp::IssueSeverity::Error)
                error += ": " + issue.message;
        return false;
    }
    backlinedsp::ui::MockEngine::applyScenario(*result.session, scenario);
    localizeSession(*result.session);
    out = std::make_unique<backlinedsp::ui::MockEngine>(std::move(*result.session), limits);
    return true;
}

/// La sesión localizada (para los arneses que construyen el MockEngine en la pila).
inline backlinedsp::SessionModel localizedSession(backlinedsp::SessionModel session)
{
    localizeSession(session);
    return session;
}

/// Como `std::make_unique<MockEngine>(session, limits)`, con la sesión localizada.
inline std::unique_ptr<backlinedsp::ui::MockEngine> makeMockEngine(backlinedsp::SessionModel session,
                                                                   backlinedsp::EditionLimits limits)
{
    localizeSession(session);
    return std::make_unique<backlinedsp::ui::MockEngine>(std::move(session), limits);
}
} // namespace backlinedsp::ui::capture_lang
