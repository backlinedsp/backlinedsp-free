# core/ — motor compartido (AGPLv3)

Motor de audio, grafo, hosting de plugins (VST3, AU, CLAP), sesiones, control MIDI/OSC, protocolo WebSocket y
componentes de UI compartidos. Pendiente, sin código aún: snapshots (sólo cabeceras), scripting Lua y LV2 (post-v1).

## Módulos

| Módulo | Propósito | Origen |
|---|---|---|
| `include/backlinedsp/Ids.h` | Ids persistentes comunes | ADR-0004, WS-015 |
| `audio/` | Dispositivo de audio, bloques y medidores | WS-010 |
| `control/` | MIDI in con learn, OSC in/out, mapa de control | WS-018 |
| `edition/` | Límites por edición y registro de módulos | WS-016 |
| `engine/` | Rol motor del ejecutable: sesión, autosave, protocolo | WS-017 |
| `graph/` | Grafo libre, rack, intercambio de grafo | WS-011 |
| `params/` | Modelo y tipos de parámetros (sólo cabeceras) | WS-012 |
| `plugins/` | Instancia, formatos VST3/AU/CLAP, escáner, editor | WS-012, WS-013, WS-032 |
| `protocol/` | Mensajes, comandos, codec y servidor WebSocket | WS-017 |
| `session/` | Modelo de sesión, JSON, autosave, set activo | WS-015, WS-016 |
| `snapshots/` | Modelo de snapshot y motor de recall (sólo cabeceras) | WS-019 |
| `src/cli/` | `backlinedsp-cli`, cliente de línea de comandos | WS-017 |
| `ui/` | Tema, widgets, vista Rack, I/O, snapshots, modo SHOW | WS-030 a WS-036 |

Punto de extensión de la interfaz (`ui/include/backlinedsp/ui/extension/UiExtension.h`, WS-190 b): las ediciones
entregan `UiExtension` (pestañas del panel de cortes, entradas de paleta, ayuda) por `AppRootOptions::extensions`; ver ADR-0015.

Tests Catch2 en `tests/` y `ui/tests/`.

No depende de `free/` ni del código de la edición de pago.
