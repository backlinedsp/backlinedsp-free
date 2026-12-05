# Avisos de terceros

BacklineDSP usa los componentes siguientes. El **texto íntegro de cada licencia** viaja con el paquete (zip e instalador)
en la carpeta `licenses/`, junto a este archivo; en el repositorio esos textos están en `tools/packaging/licenses/`
`licenses/INDEX.md` anota de dónde se copió cada uno y `licenses/REQUIRED.txt` es la lista que `tools/package.sh`
exige: si falta alguno, el paquete no se genera. Las versiones salen de `cmake/BacklineDSPDependencies.cmake` (FetchContent con
tags fijos) y de `remote-ui/package-lock.json`.

## Licencia de BacklineDSP Free

BacklineDSP Free se distribuye bajo la **GNU AGPLv3** (archivo `LICENSE`). La tabla de compatibilidad de cada dependencia con la
AGPLv3, con la fuente de cada dato y lo que está sin confirmar, está en `licenses/INDEX.md`. El ASIO SDK de Steinberg se usa bajo su
opción GPLv3 (combinación permitida por la sección 13 de ambas licencias): por eso el paquete lleva también `licenses/GPL-3.0.txt`.

## Componentes compilados en los ejecutables (`backlinedsp-free.exe`, `backlinedsp-cli.exe`)

| Componente | Versión | Licencia | Texto de la licencia (en el paquete) |
|---|---|---|---|
| JUCE | 8.0.16-security | AGPLv3 o licencia comercial JUCE (esta edición: AGPLv3) | `licenses/JUCE.txt` (sólo enlaza a la AGPLv3; el paquete lleva el texto de la AGPLv3 en `LICENSE`) |
| VST3 SDK (incluido en JUCE) | 3.8.0 | MIT | `licenses/VST3-SDK.txt` |
| ASIO SDK (incluido en JUCE) | 2025 (Steinberg) | GPLv3 | `licenses/ASIO-SDK.txt` |
| CLAP | 1.2.10 | MIT | `licenses/CLAP.txt` |
| nlohmann/json | v3.12.0 | MIT | `licenses/nlohmann-json.txt` |
| ixwebsocket | v12.1.0 (sin TLS ni zlib; en Windows con un parche propio, ver más abajo) | BSD-3-Clause | `licenses/ixwebsocket.txt` |
| zlib (incluido en JUCE, `juce_core`) | 1.x (copyright 1995-2022) | zlib | `licenses/zlib.txt` |
| libpng (incluido en JUCE, `juce_graphics`) | la de JUCE 8.0.16 | PNG Reference Library License v2 | `licenses/libpng.txt` |
| libjpeg de IJG (incluido en JUCE, `juce_graphics`) | release 9f | licencia IJG | `licenses/libjpeg-IJG-README.txt` (sección «LEGAL ISSUES») |
| libFLAC (incluido en JUCE, `juce_audio_formats`) | la de JUCE 8.0.16 | BSD-3-Clause | `licenses/libFLAC.txt` |
| libogg / libvorbis (incluidos en JUCE, `juce_audio_formats`) | libvorbis 1.3.7 | BSD-3-Clause | `licenses/libvorbis.txt`, `licenses/ogg-vorbis-JUCE-aviso.txt` |
| HarfBuzz (incluido en JUCE, `juce_graphics`) | la de JUCE 8.0.16 | «Old MIT» | `licenses/harfbuzz.txt` |
| SheenBidi (incluido en JUCE, `juce_graphics`) | la de JUCE 8.0.16 | Apache-2.0 | `licenses/SheenBidi-Apache-2.0.txt` |
| IBM Plex Sans (Regular, SemiBold) e IBM Plex Mono (SemiBold) (sólo la UI de escritorio, embebidas sin modificar) | Sans 3.005, Mono 2.005 (repositorio `IBM/plex`) | SIL Open Font License 1.1 (nombre reservado «Plex») | `licenses/IBM-Plex-OFL.txt`; el texto completo va también abajo |

Aviso exigido por la licencia IJG (condición 2: «If only executable code is distributed, then the accompanying
documentation must state that "this software is based in part on the work of the Independent JPEG Group"»): this software is
based in part on the work of the Independent JPEG Group.

No viajan en el paquete: Catch2 v3.16.1 (BSL-1.0; sólo tests) y, de JUCE, los módulos y SDK que BacklineDSP no
enlaza (Oboe, AudioUnitSDK, AAX, LV2, Box2D, choc).

### ixwebsocket compilado con un parche propio

En Windows, ixwebsocket v12.1.0 se compila con **una copia modificada de `IXSocket.cpp`**: la función
`Socket::isReadyToWrite()` espera con `select()` sin la interrupción, en lugar de `poll(..., _selectInterrupt)`, para que el
servidor no deje de leer a un cliente cuyo socket se llena. El parche lo aplica `backlinedsp_patch_ixwebsocket()` en
`cmake/BacklineDSPDependencies.cmake` (el texto original y la explicación están allí) y deja la copia en el árbol de build;
las fuentes descargadas no se tocan. La licencia BSD-3-Clause no exige declararlo, pero se declara aquí por transparencia.

## Remoto web (`remote-ui/`)

Dependencias npm de construcción y prueba, fijadas por `remote-ui/package-lock.json`. A `remote-ui/dist/` (que el paquete
copia y el motor sirve por HTTP) llegan sólo el runtime de Svelte con sus dependencias de runtime, el ayudante de precarga de
módulos de Vite y las fuentes IBM Plex (el texto de su licencia viaja también en `remote-ui/fonts/OFL.txt`).

| Componente | Versión | Licencia | Texto de la licencia (en el paquete) | ¿Llega a `dist/`? |
|---|---|---|---|---|
| Svelte (runtime) | 5.57.3 | MIT | `licenses/svelte.txt` | sí |
| clsx (dependencia de runtime de Svelte) | 2.1.1 | MIT | `licenses/clsx.txt` | sí (incrustado en `index-*.js`) |
| esm-env (dependencia de runtime de Svelte) | 1.2.2 | MIT | `licenses/esm-env.txt` | sí (incrustado en `index-*.js`) |
| Vite (ayudante de precarga de módulos) | 8.3.5 | MIT | `licenses/vite.txt` | sí (el fragmento inicial de `index-*.js`) |
| @sveltejs/vite-plugin-svelte | 7.3.1 | MIT | — | no (sólo construcción) |
| TypeScript | 7.0.2 | Apache-2.0 | — | no (sólo construcción) |
| Vitest | 5.0.5 | MIT | — | no (sólo tests) |
| ws | 8.22.0 | MIT | — | no (sólo tests) |

Las demás dependencias transitivas de esos paquetes (en `remote-ui/package-lock.json`) son de construcción o prueba y no
llegan a `dist/`.

## Tipografía: IBM Plex

La interfaz de escritorio incluye `IBMPlexSans-Regular.ttf`, `IBMPlexSans-SemiBold.ttf` e `IBMPlexMono-SemiBold.ttf`, tal
como los publica IBM en https://github.com/IBM/plex, sin modificar. Van como recurso binario del ejecutable de la UI
(el motor, que es otro proceso, no las carga). Texto de la licencia que acompaña a esas fuentes:

```text
Copyright © 2017 IBM Corp. with Reserved Font Name "Plex"

This Font Software is licensed under the SIL Open Font License, Version 1.1.

This license is copied below, and is also available with a FAQ at: http://scripts.sil.org/OFL


-----------------------------------------------------------
SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007
-----------------------------------------------------------

PREAMBLE
The goals of the Open Font License (OFL) are to stimulate worldwide
development of collaborative font projects, to support the font creation
efforts of academic and linguistic communities, and to provide a free and
open framework in which fonts may be shared and improved in partnership
with others.

The OFL allows the licensed fonts to be used, studied, modified and
redistributed freely as long as they are not sold by themselves. The
fonts, including any derivative works, can be bundled, embedded, 
redistributed and/or sold with any software provided that any reserved
names are not used by derivative works. The fonts and derivatives,
however, cannot be released under any other type of license. The
requirement for fonts to remain under this license does not apply
to any document created using the fonts or their derivatives.

DEFINITIONS
"Font Software" refers to the set of files released by the Copyright
Holder(s) under this license and clearly marked as such. This may
include source files, build scripts and documentation.

"Reserved Font Name" refers to any names specified as such after the
copyright statement(s).

"Original Version" refers to the collection of Font Software components as
distributed by the Copyright Holder(s).

"Modified Version" refers to any derivative made by adding to, deleting,
or substituting -- in part or in whole -- any of the components of the
Original Version, by changing formats or by porting the Font Software to a
new environment.

"Author" refers to any designer, engineer, programmer, technical
writer or other person who contributed to the Font Software.

PERMISSION & CONDITIONS
Permission is hereby granted, free of charge, to any person obtaining
a copy of the Font Software, to use, study, copy, merge, embed, modify,
redistribute, and sell modified and unmodified copies of the Font
Software, subject to the following conditions:

1) Neither the Font Software nor any of its individual components,
in Original or Modified Versions, may be sold by itself.

2) Original or Modified Versions of the Font Software may be bundled,
redistributed and/or sold with any software, provided that each copy
contains the above copyright notice and this license. These can be
included either as stand-alone text files, human-readable headers or
in the appropriate machine-readable metadata fields within text or
binary files as long as those fields can be easily viewed by the user.

3) No Modified Version of the Font Software may use the Reserved Font
Name(s) unless explicit written permission is granted by the corresponding
Copyright Holder. This restriction only applies to the primary font name as
presented to the users.

4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
Software shall not be used to promote, endorse or advertise any
Modified Version, except to acknowledge the contribution(s) of the
Copyright Holder(s) and the Author(s) or with their explicit written
permission.

5) The Font Software, modified or unmodified, in part or in whole,
must be distributed entirely under this license, and must not be
distributed under any other license. The requirement for fonts to
remain under this license does not apply to any document created
using the Font Software.

TERMINATION
This license becomes null and void if any of the above conditions are
not met.

DISCLAIMER
THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.
```

"ASIO" es una marca registrada de Steinberg Media Technologies GmbH. "VST" es una marca registrada de Steinberg Media Technologies GmbH.
