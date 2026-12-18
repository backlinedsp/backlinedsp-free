// WS-250 (a): carpeta temporal de los tests dentro del repositorio. Sin JUCE.
//
// Todo ejecutable de test enlaza `backlinedsp-test-tmp` (cmake/BacklineDSPTestTmp.cmake); su inicialización estática
// redirige TMP/TEMP/TMPDIR/TEMPDIR a `<raíz>/sys` antes de `main`. `ScratchDir` crea carpetas únicas bajo la raíz.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace backlinedsp::testing
{
/// Raíz de los temporales de test (por defecto `build/<preset>/t`). `BACKLINEDSP_TEST_TMP` la cambia, pero sólo si
/// queda dentro del repositorio: si no, avisa por stderr y devuelve la de por defecto.
std::filesystem::path testTmpRoot();

/// Carpeta que sustituye a la temporal del sistema durante el test (`<raíz>/sys`).
std::filesystem::path testTmpSys();

/// ¿Está `path` dentro de `root`? (comparación por componentes; sin distinguir mayúsculas en Windows)
bool isInside(const std::filesystem::path& path, const std::filesystem::path& root);

/// ¿Es `tag` una etiqueta válida para `ScratchDir`? Sólo letras, cifras, «.», «_» y «-», sin ser sólo puntos
/// (rechaza vacía, «..», separadores, rutas absolutas y «C:»).
bool isValidScratchTag(std::string_view tag);

/// Borra `folder` (recursivo) sólo si, ya resuelta (enlaces incluidos), queda ESTRICTAMENTE dentro de `root`. Una
/// carpeta fuera de la raíz, la propia raíz o una ruta con «..» no se toca y devuelve false. Es lo que usa el
/// destructor.
bool removeInsideRoot(const std::filesystem::path& folder, const std::filesystem::path& root);

/// WS-366: primer puerto de la ventana de 500 puertos que este proceso de test reclama en exclusiva. Cada proceso toma
/// un «hueco» (de 36) bloqueando un archivo `build/port-slots/slot-<k>.lock` mientras viva (el sistema lo libera al
/// morir el proceso, también si cae): dos procesos de test en paralelo nunca comparten ventana. Las ventanas van de
/// 31000 a 48999 (fuera de 9470-9479, de los puertos fijos 29xxx de otros tests y del rango dinámico de Windows, desde
/// 49152). Si los 36 huecos están ocupados (más de 36 procesos a la vez), usa uno derivado del pid y avisa por stderr.
std::uint16_t testPortWindowBase();

/// WS-366: true si la ventana de este proceso está bloqueada de verdad: volver a pedir su bloqueo (en este mismo
/// proceso) falla. Es lo que impide que otro proceso reciba la misma ventana. false con el hueco de respaldo por pid.
bool testPortWindowIsExclusive();

/// Carpeta única `<raíz>/<etiqueta>-<pid>-<n>`. Se crea al construir y se borra, sólo ella, al destruir.
/// Una etiqueta no válida (CA-c-0) lanza `std::invalid_argument` SIN crear nada: en un test, el test falla; nunca se
/// borra nada. Si la carpeta no se puede crear lanza `std::runtime_error`; el destructor sólo borra lo que este objeto
/// creó y lo hace con `removeInsideRoot`.
class ScratchDir
{
public:
    explicit ScratchDir(std::string_view tag);
    ~ScratchDir();
    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;

    const std::filesystem::path& path() const
    {
        return path_;
    }
    /// Subcarpeta `name` de esta carpeta (se crea si no existe). `name` debe ser relativa y sin «..»; si no, lanza
    /// `std::invalid_argument`.
    std::filesystem::path folder(std::string_view name) const;

private:
    std::filesystem::path path_;
    std::filesystem::path root_;
};
} // namespace backlinedsp::testing
