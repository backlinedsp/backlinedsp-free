#pragma once

#include "backlinedsp/ui/Density.h"
#include "backlinedsp/ui/TypeScale.h"

#include <juce_graphics/juce_graphics.h>

#include <filesystem>

// WS-072 (ADR-0010, decisión 1 y anexo F): tipografía v2. IBM Plex Sans Regular y SemiBold e IBM Plex Mono SemiBold
// (OFL 1.1, sin modificar) van embebidas como recurso binario y se registran con `Typeface::createSystemTypefaceFor`
// una vez por proceso. Si faltan o no se pueden leer, `font()` devuelve la fuente sans o mono del sistema (y lo anota
// en el log), con el mismo tamaño de em. `loadFrom` permite sustituirlas por archivos de una carpeta (opción
// `--fonts-dir` y pruebas).
namespace backlinedsp::ui
{
/// @thread main. Los tipos de letra se crean y se leen sólo en el hilo de mensajes.
class FontRegistry
{
public:
    enum class Source
    {
        System,   ///< reserva: fuentes del sistema
        Embedded, ///< recursos binarios del ejecutable
        Directory ///< archivos de una carpeta
    };

    static constexpr const char* sansRegularFile = "IBMPlexSans-Regular.ttf";
    static constexpr const char* sansSemiBoldFile = "IBMPlexSans-SemiBold.ttf";
    static constexpr const char* monoSemiBoldFile = "IBMPlexMono-SemiBold.ttf";

    /// Registro del proceso. Las pruebas pueden crear los suyos con el constructor.
    static FontRegistry& instance();

    FontRegistry() = default;

    /// Suelta los tipos de letra del registro (vuelve a la reserva del sistema y no recarga). Se llama al cerrar la app
    /// y en un `atexit`, antes de que JUCE destruya su estado interno (WS-240 2a). Idempotente.
    void release() noexcept;

    /// Lee las tres fuentes de `directory`. Devuelve false (y deja el estado anterior) si falta alguna o no es válida.
    bool loadFrom(const std::filesystem::path& directory);

    /// Registra las tres fuentes embebidas. false si el sistema las rechaza.
    bool loadEmbedded();

    /// Carga las embebidas la primera vez. Devuelve `embedded()`.
    bool ensureLoaded();

    /// true si Plex está cargada (de recursos o de carpeta); false = se usa la reserva del sistema.
    [[nodiscard]] bool embedded() const noexcept
    {
        return source_ != Source::System;
    }
    [[nodiscard]] Source source() const noexcept
    {
        return source_;
    }

    /// Fuente de un papel tipográfico con em ya escalado (`withTypeface` + `withPointHeight`).
    [[nodiscard]] juce::Font font(TypeRole role, Density d, TextScale s) const;
    [[nodiscard]] juce::Font font(TypeRole role, Density d) const
    {
        return font(role, d, currentTextScale());
    }
    /// WS-180 (a): fuente de un rol de la escala de la consola (dirección A) con su em y espaciado.
    [[nodiscard]] juce::Font consoleFont(ConsoleRole role, Density d, TextScale s) const;
    [[nodiscard]] juce::Font consoleFont(ConsoleRole role, Density d) const
    {
        return consoleFont(role, d, currentTextScale());
    }
    /// Tipo embebido (Plex Sans normal o seminegrita; Plex Mono) o nulo si se usa la reserva del sistema (WS-141:
    /// `Theme::uiFontAt`).
    [[nodiscard]] juce::Typeface::Ptr typeface(bool strong, bool mono) const
    {
        return mono ? monoSemiBold_ : (strong ? sansSemiBold_ : sansRegular_);
    }
    /// Fuente suelta por em, peso y familia (para glifos y rótulos que no son un papel).
    [[nodiscard]] juce::Font fontForEm(float emPx, bool strong, bool mono) const;

private:
    bool adopt(const void* sansRegular, std::size_t sansRegularSize, const void* sansSemiBold,
               std::size_t sansSemiBoldSize, const void* monoSemiBold, std::size_t monoSemiBoldSize, Source source);

    juce::Typeface::Ptr sansRegular_, sansSemiBold_, monoSemiBold_;
    Source source_ = Source::System;
    bool attemptedEmbedded_ = false;
};
} // namespace backlinedsp::ui
