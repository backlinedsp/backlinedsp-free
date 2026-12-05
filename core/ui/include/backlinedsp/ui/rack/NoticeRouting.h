#pragma once

// WS-253 (a): a dónde va cada clase de aviso. Sin cajas flotantes sólo hay dos canales (más el silencio):
//  · la LÍNEA DE MOTIVO de la franja de modos: lo que dice por qué algo no se pudo y las pistas de gesto;
//  · la LISTA DE AVISOS (indicador «Avisos» de la franja de modos): sucesos que el usuario no provocó y fallos;
//  · NADA: lo que el usuario acaba de hacer y ya ve en pantalla («Canal en mute», «Cable creado», «Cue: X»…).
// Es la tabla única que consultan `RackView` y `AppShell`; la parte b de WS-253 reclasifica los avisos sueltos uno a
// uno llamando a la clase que les corresponda. Lógica pura y sin JUCE.
// @thread main

#include <cstdint>

namespace backlinedsp::ui
{
enum class NoticeClass : std::uint8_t
{
    Confirmation, ///< «Canal en mute», «Cable creado»: confirma lo que el usuario acaba de hacer
    CommandError, ///< una orden rechazada o bloqueada (SHOW, límites, «no válida»)
    GestureHint,  ///< pista mientras dura un gesto («Toca SHOW otra vez…»)
    Event,        ///< algo que el usuario no provocó y conviene saber (solos quitados, sesión importada)
    Failure       ///< algo que afecta al sonido (interfaz perdida, plugin que no carga): indicador en rojo
};

enum class NoticeChannel : std::uint8_t
{
    None,       ///< no se muestra
    ReasonLine, ///< línea de motivo de la franja de modos
    AlertList   ///< lista de avisos (indicador «Avisos»)
};

[[nodiscard]] constexpr NoticeChannel channelFor(NoticeClass cls) noexcept
{
    switch (cls)
    {
    case NoticeClass::Confirmation:
        return NoticeChannel::None;
    case NoticeClass::CommandError:
    case NoticeClass::GestureHint:
        return NoticeChannel::ReasonLine;
    case NoticeClass::Event:
    case NoticeClass::Failure:
        return NoticeChannel::AlertList;
    }
    return NoticeChannel::None;
}
} // namespace backlinedsp::ui
