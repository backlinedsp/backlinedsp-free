# Plugin de tortura (WS-020)

Plugin VST3 (AU en macOS) que hace a propósito lo que un plugin malo puede hacer, para probar el host sin depender de
plugins comerciales. Es un DLL aparte con su propia copia de JUCE: no enlaza `backlinedsp-juce`.

**Nunca se instala.** `COPY_PLUGIN_AFTER_BUILD` está apagado y los tests lo cargan por la ruta del árbol de build
(`build/<preset>/tools/torture-plugin/ws-torture_artefacts/<config>/VST3/BacklineDSP Torture.vst3`). No lo copies a
`C:\Program Files\Common Files\VST3` ni a `~/Library/Audio/Plug-Ins`: un escáner del sistema lo cargaría.

Opción de CMake `BACKLINEDSP_BUILD_TORTURE` (ON por defecto). Compilarlo añade unos 40 s a un build limpio (JUCE se
compila otra vez para el DLL); en `*-pro` puede ponerse OFF.

## Parámetros

| Id | Rango | Qué hace |
|---|---|---|
| `latency` | 0-16384 muestras | latencia reportada; cambio en caliente con `setLatencySamples` |
| `latencyFromAudio` | bool | si está activo, la latencia se aplica desde `processBlock`; si no, desde un temporizador de main (10 ms) |
| `tail` | 0-30 s | cola reportada |
| `cpuBurn` | 0-100 % | bucle de cálculo real durante ese porcentaje del periodo del bloque |
| `hangMs` | 0-5000 | bloquea `process` ese tiempo (sólo con `armed`) |
| `allocInProcess` | bool | `new`/`delete` en cada bloque |
| `output` | passthrough, silence, nan, dc | señal de salida |
| `crashOn` | none, load, prepare, process, editor | violación de acceso (SIGABRT fuera de Windows) en ese momento (sólo con `armed`) |
| `armed` | bool, apagado | sin él, `crashOn` y `hangMs` no hacen nada |
| `gain` | 0-2 | ganancia en passthrough |
| `processAllocs` | sólo lectura | asignaciones hechas dentro de `process` (contador propio del plugin) |

El estado es un blob versionado (`WSTT`, versión 1) con todos los parámetros salvo `processAllocs`.

## Configuración sin UI

- Variable de entorno `WS_TORTURE="latency=512,crashOn=load,armed=true"` leída al construirse el plugin. Valores: número,
  `true/false/on/off` o el nombre de la opción.
- Archivo opcional `ws-torture.json` (objeto plano clave-valor) junto al binario. La variable manda sobre el archivo.

## Violaciones deliberadas (CA4)

Con todo por defecto (`armed=false`, `allocInProcess=false`, `cpuBurn=0`, `output=passthrough`) `process` es
transparente: no asigna, no bloquea y no escribe parámetros. Las violaciones son sólo estas: `allocInProcess`,
`cpuBurn`, `hangMs`, `crashOn=process`, `output=nan` y `latencyFromAudio` (que llama a `setLatencySamples` desde el hilo
de audio, como hacen algunos plugins).

## Usos por tarea

- **WS-013** (escáner): `WS_TORTURE=armed=true,crashOn=load` hace caer el proceso escáner al cargar el plugin.
- **WS-011 (b/c)** (grafo): cambios de latencia en caliente y medida de `kLatencySettleMs` (ADR-0006 anexo I). Los tests
  `[.][measure]` cambian la latencia cada 80 ms.
- **WS-034 / WS-042** (xruns visibles): `cpuBurn=90..100` y, a mano, `hangMs`.
- **WS-014** (CLAP): sirve de referencia de comportamiento; la versión CLAP no existe todavía.
- Manual: ejemplos de plugin problemático.

## Seguridad en tests

Los tests automáticos no usan `hangMs`, el crash corre en un proceso hijo (el ejecutable de tests con un test oculto) y
no se abre ningún dispositivo de audio ni ventana. El hijo desactiva el diálogo de errores de Windows.
