#pragma once

// WS-123 (parte UI): ventanas *owned* de la app que viven en otro proceso (los editores de plugin del motor). Todo el
// código del sistema operativo de la mitigación «soltar y recuperar» vive detrás de esta interfaz mínima para poder
// sustituirla en las pruebas (ver rack/OwnerCouplingLogic.h para la decisión y EditorOwnership.h para la orquestación).
//
// Soltar = `SetWindowLongPtr(ventana, GWLP_HWNDPARENT, 0)`; recuperar = lo mismo con la ventana de la app. Se hace
// desde el hilo de la app: con el hilo main del motor bloqueado, el SO deja cambiar el dueño de una ventana de otro
// proceso (medido por el motor: 1,2 ms soltando, 0,1 ms recuperando con el motor libre). Nunca activa nada.

#include <cstdint>
#include <memory>
#include <vector>

namespace backlinedsp::ui
{
class OwnedWindows
{
public:
    /// Qué ventanas cuentan como «de otro»: las de otros procesos (producción) o, en las pruebas con el motor en el
    /// propio proceso, las de otros hilos. Las ventanas del propio hilo de la app que el SO le pone como dueña (las de
    /// IME) no se tocan nunca.
    enum class Scope : std::uint8_t
    {
        OtherProcess,
        OtherThread
    };

    struct Recovery
    {
        int recovered = 0; ///< vuelven a tener a la app como dueña
        int gone = 0;      ///< la ventana ya no existe (el motor la cerró o murió)
        int failed = 0;    ///< existe pero el SO no aceptó el dueño: hay que cerrarla y reabrirla
    };

    virtual ~OwnedWindows() = default;

    /// Suelta TODAS las ventanas de nivel superior (visibles u ocultas) de otros procesos cuyo dueño es `appWindow`
    /// (el HWND de la ventana de la app) y las recuerda. Devuelve cuántas soltó en esta llamada. @thread UI
    virtual int release(void* appWindow) = 0;
    /// Vuelve a poner a `appWindow` como dueña de las ventanas soltadas y las deja encima de ella (orden Z). Sólo con
    /// el motor libre. @thread UI
    virtual Recovery recover(void* appWindow) = 0;
    /// Cuántas ventanas hay soltadas ahora.
    [[nodiscard]] virtual int held() const = 0;
    /// Olvida las soltadas sin tocarlas (el motor cayó y el SO ya las liberó o las destruyó).
    virtual void forget() = 0;
    /// Handles (HWND como número) de las soltadas, para el registro y las pruebas.
    [[nodiscard]] virtual std::vector<std::uint64_t> heldHandles() const = 0;

    /// Implementación del sistema: en Windows usa `EnumWindows` y `SetWindowLongPtr`; en el resto no hace nada (el
    /// equivalente de macOS, `addChildWindow:`, queda anotado para WS-042).
    static std::shared_ptr<OwnedWindows> createNative(Scope scope = Scope::OtherProcess);
};
} // namespace backlinedsp::ui
