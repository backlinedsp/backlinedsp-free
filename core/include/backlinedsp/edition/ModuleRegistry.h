#pragma once

// Registro de módulos opcionales: cada edición registra sus funciones exclusivas por interfaz y el motor sólo pregunta
// qué módulos tiene, nunca qué edición es. WS-260 (e2, ADR-0015 I4 y su enmienda del 2026-11-26): cada módulo arranca
// con un EngineModuleHost atado a su id (EngineExtension.h) y la app los aporta en EngineOptions::modules; la Free no
// aporta ninguno.

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace backlinedsp
{
class EngineModuleHost; // backlinedsp/edition/EngineExtension.h

/// Módulo opcional del motor (WS-190 h). Además de esta interfaz, cada módulo
/// implementa las interfaces de extensión que aporta (ProtocolExtension, EngineObserver, RecallShaper…) y el motor las
/// descubre con ModuleRegistry::extensions<T>(). Se destruye en main después de stop().
/// @thread main @owner ModuleRegistry (dueño único desde add() hasta su destructor) @blocking ver métodos
class EngineModule
{
public:
    virtual ~EngineModule() = default;

    /// Id estable de dos o más segmentos `[a-z][a-z0-9]*` (p. ej. "acme.diag"): sale en `welcome.modules` y es el
    /// prefijo de sus órdenes, sus avisos y su clave `modules.<id>`. @thread any @owner vista prestada, válida mientras
    /// viva el módulo @blocking rt
    virtual std::string_view id() const noexcept = 0;

    /// Arranca con su anfitrión, tras abrir la sesión inicial y antes de crear el audio y el servidor. false o una
    /// excepción = no disponible: el motor sigue sin él y avisa `engine.moduleUnavailable`. Debe volver pronto
    /// (orientativo < 500 ms); lo largo, a un hilo propio que se une en stop(). El anfitrión vive hasta después de
    /// destruir el módulo. Si devuelve false después de lanzar un hilo, el módulo debe unirlo él mismo (en su
    /// destructor): stopAll() sólo llama a stop() de los que arrancaron. @thread main @owner sin transferencia
    /// @blocking sí (puede leer disco o lanzar procesos)
    virtual bool start(EngineModuleHost& host) = 0;

    /// Para el módulo (une sus hilos); sólo si start() devolvió true. @thread main @owner sin transferencia @blocking
    /// sí
    virtual void stop() = 0;
};

/// Id de módulo válido: dos o más segmentos `[a-z][a-z0-9]*` separados por un punto, como mucho 64 caracteres. Pura.
/// @thread any @owner valor @blocking rt
[[nodiscard]] bool isValidModuleId(std::string_view id) noexcept;

/// Registro de módulos. Lo llena el motor al arrancar (con lo que da EngineOptions::modules) y queda inmutable tras
/// startAll(). Implementa WS-016; ampliado en WS-260 (e2).
/// @thread main @owner composition root del motor @blocking no
class ModuleRegistry
{
public:
    /// Registra un módulo; false si es nulo, su id no es válido, ya existe, uno es prefijo del otro más "."
    /// ("test.probe" y "test.probe.sub") o ya se llamó a startAll(). @thread main @owner toma la propiedad de `module`
    /// (si devuelve false lo destruye) @blocking no
    bool add(std::unique_ptr<EngineModule> module);

    /// Busca por id. @thread main @owner puntero prestado, válido hasta el destructor del registro @blocking no
    EngineModule* find(std::string_view id) const noexcept;

    /// Ids de los módulos que no fallaron al arrancar, en orden de registro (para `welcome.modules`).
    /// @thread main @owner devuelve una copia @blocking no
    std::vector<std::string> ids() const;

    /// Arranca en orden de registro con el anfitrión que da `hostFor(id)`; una excepción cuenta como false. Devuelve
    /// los ids que fallaron. @thread main @owner sin transferencia @blocking sí
    std::vector<std::string> startAll(const std::function<EngineModuleHost&(std::string_view id)>& hostFor);

    /// "start() devolvió false" o el what() de la excepción; vacío si no falló. @thread main @owner devuelve una copia
    /// @blocking no
    [[nodiscard]] std::string failureReason(std::string_view id) const;

    /// Para en orden inverso los que arrancaron (una sola vez); una excepción de stop() no corta el resto. Devuelve los
    /// ids cuyo stop() lanzó. @thread main @owner sin transferencia @blocking sí
    std::vector<std::string> stopAll();

    /// Módulos que implementan la interfaz de extensión `Extension`, en orden de registro, sin los que fallaron al
    /// arrancar. @thread main @owner punteros prestados, válidos hasta el destructor del registro @blocking no (asigna)
    template <typename Extension> std::vector<Extension*> extensions() const
    {
        std::vector<Extension*> found;
        for (const auto& module : modules_)
            if (!hasFailed(module->id()))
                if (auto* extension = dynamic_cast<Extension*>(module.get()))
                    found.push_back(extension);
        return found;
    }

private:
    bool hasFailed(std::string_view id) const noexcept;

    struct Failure
    {
        std::string id;
        std::string reason;
    };

    std::vector<std::unique_ptr<EngineModule>> modules_;
    std::vector<Failure> failures_;    ///< módulos cuyo start() devolvió false o lanzó (WS-016, WS-260)
    std::vector<std::string> running_; ///< los que arrancaron y aún no se pararon, en orden de arranque
    bool started_ = false;
};
} // namespace backlinedsp
