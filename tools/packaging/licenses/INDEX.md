# Procedencia de los textos de licencia

Cada archivo `.txt` de esta carpeta es una copia **tal cual** (byte a byte, salvo que git normaliza los finales de línea a LF)
del archivo de licencia que acompaña a la dependencia; no se ha resumido, traducido ni reescrito. La procedencia va aquí y no
dentro de los textos. Las rutas son relativas a la raíz de cada dependencia (en una compilación, `build/<preset>/_deps/<nombre>-src/`
para las de FetchContent y `remote-ui/node_modules/<paquete>/` para las del remoto web). La lista que exige `tools/package.sh`
es `REQUIRED.txt`.

| Archivo | Componente y versión | Ruta de origen |
|---|---|---|
| `JUCE.txt` | JUCE 8.0.16 (tag `8.0.16-security`, commit `ea77444`) | `juce-src/LICENSE.md` |
| `VST3-SDK.txt` | VST3 SDK 3.8.0 (dentro de JUCE) | `juce-src/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt` |
| `ASIO-SDK.txt` | ASIO SDK 2025 (dentro de JUCE) | `juce-src/modules/juce_audio_devices/native/asio/LICENSE.txt` |
| `GPL-3.0.txt` | Texto de la GNU GPLv3 (29 June 2007) | `LICENSE-GPL.md` de la raíz del repositorio hasta el cambio de la Free a AGPLv3 (el ASIO SDK se usa bajo esta licencia); procedencia externa **sin confirmar** byte a byte contra gnu.org |
| `CLAP.txt` | CLAP 1.2.10 | `clap-src/LICENSE` |
| `nlohmann-json.txt` | nlohmann/json v3.12.0 | `nlohmann_json-src/LICENSE.MIT` |
| `ixwebsocket.txt` | ixwebsocket v12.1.0 (commit `bf7ad53c`) | `ixwebsocket-src/LICENSE.txt` |
| `IBM-Plex-OFL.txt` | IBM Plex Sans 3.005 / Mono 2.005 | `core/ui/resources/fonts/LICENSE-OFL.txt` del repositorio (idéntico a `remote-ui/dist/fonts/OFL.txt`) |
| `zlib.txt` | zlib 1.x de JUCE (copyright 1995-2022) | `juce-src/modules/juce_core/zip/zlib/LICENSE` |
| `libpng.txt` | libpng de JUCE (PNG Reference Library License v2) | `juce-src/modules/juce_graphics/image_formats/pnglib/LICENSE` |
| `libjpeg-IJG-README.txt` | libjpeg de IJG, release 9f (14-ene-2024) | `juce-src/modules/juce_graphics/image_formats/jpglib/README` (el aviso legal es su sección «LEGAL ISSUES») |
| `libFLAC.txt` | libFLAC de JUCE | `juce-src/modules/juce_audio_formats/codecs/flac/Flac Licence.txt` |
| `ogg-vorbis-JUCE-aviso.txt` | libogg/libvorbis de JUCE | `juce-src/modules/juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt` |
| `libvorbis.txt` | libvorbis 1.3.7 | `juce-src/modules/juce_audio_formats/codecs/oggvorbis/libvorbis-1.3.7/COPYING` |
| `harfbuzz.txt` | HarfBuzz de JUCE | `juce-src/modules/juce_graphics/fonts/harfbuzz/COPYING` |
| `SheenBidi-Apache-2.0.txt` | SheenBidi de JUCE | `juce-src/modules/juce_graphics/unicode/sheenbidi/LICENSE` |
| `svelte.txt` | Svelte 5.57.3 | `remote-ui/node_modules/svelte/LICENSE.md` |
| `clsx.txt` | clsx 2.1.1 | `remote-ui/node_modules/clsx/license` |
| `esm-env.txt` | esm-env 1.2.2 | `remote-ui/node_modules/esm-env/LICENSE` |
| `vite.txt` | Vite 8.3.5 | `remote-ui/node_modules/vite/LICENSE.md` |

## Texto de la AGPLv3

El archivo `LICENSE` de la raíz (texto íntegro de la GNU AGPLv3) viaja en el paquete y en el instalador. `JUCE.txt` sólo enlaza a la
AGPLv3; el texto completo no estaba en `juce-src` ni en `node_modules`.

## Licencia de BacklineDSP Free y compatibilidad de las dependencias con la AGPLv3

BacklineDSP Free (`core/`, `free/`) se distribuye bajo la **GNU AGPLv3** (archivo `LICENSE` en la raíz del paquete). Esta tabla anota,
para cada dependencia que viaja, qué dice **el texto de su licencia que está en esta carpeta** y qué se concluye. Lo que no se puede
confirmar con un texto en disco va marcado **«sin confirmar»**: son afirmaciones generales sobre compatibilidad de licencias
(Free Software Foundation) cuyo texto no está en el repositorio y que debe confirmar el abogado.

| Componente | Licencia según el texto en esta carpeta | Uso en Free | Compatibilidad con la AGPLv3 | Estado |
|---|---|---|---|---|
| JUCE 8.0.16 | `JUCE.txt`: «dual-licensed under the AGPLv3 and the commercial JUCE licence» | módulos bajo la **AGPLv3** (no la licencia comercial) | misma licencia | confirmado por el texto |
| ASIO SDK 2025 (en JUCE) | `ASIO-SDK.txt`: «Steinberg ASIO License, or alternatively … GPL Version 3» | opción **GPLv3** | combinación permitida por la sección 13 de la GPLv3 («permission to link or combine any covered work with a work licensed under version 3 of the GNU Affero General Public License», texto en `GPL-3.0.txt`) y la sección 13 de la AGPLv3 (recíproca) | lado GPLv3: confirmado por el texto; lado AGPLv3: **sin confirmar** hasta contrastar con el texto oficial de `LICENSE` |
| VST3 SDK 3.8.0 (en JUCE) | `VST3-SDK.txt`: MIT | tal cual | licencia permisiva | permisiva: **sin confirmar** (afirmación de la FSF no incluida) |
| CLAP 1.2.10 | `CLAP.txt`: MIT | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| nlohmann/json v3.12.0 | `nlohmann-json.txt`: MIT | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| ixwebsocket v12.1.0 | `ixwebsocket.txt`: BSD-3-Clause | tal cual (con un parche propio en Windows, ver `THIRD_PARTY_NOTICES.md`) | licencia permisiva | **sin confirmar** (ídem) |
| zlib (en JUCE) | `zlib.txt`: licencia zlib | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| libpng (en JUCE) | `libpng.txt`: PNG Reference Library License v2 | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| libjpeg de IJG (en JUCE) | `libjpeg-IJG-README.txt`, sección «LEGAL ISSUES» | tal cual, con el aviso exigido por la licencia IJG | licencia tipo BSD con aviso obligatorio | **sin confirmar** (ídem); el aviso consta en `THIRD_PARTY_NOTICES.md` |
| libFLAC (en JUCE) | `libFLAC.txt`: BSD-3-Clause | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| libogg / libvorbis | `libvorbis.txt` (BSD-3-Clause), `ogg-vorbis-JUCE-aviso.txt` | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| HarfBuzz (en JUCE) | `harfbuzz.txt`: «Old MIT» | tal cual | licencia permisiva | **sin confirmar** (ídem) |
| SheenBidi (en JUCE) | `SheenBidi-Apache-2.0.txt`: Apache-2.0 | tal cual | Apache-2.0 con la GPLv3/AGPLv3 (no con la GPLv2) | **sin confirmar** (ídem) |
| IBM Plex (fuentes) | `IBM-Plex-OFL.txt`: SIL OFL 1.1 | embebidas sin modificar (no se venden por separado) | las fuentes conservan la OFL; el texto de la OFL permite embeberlas en software con cualquier licencia | confirmado por el texto de la OFL (condiciones 1 y 2); la relación con la AGPLv3: **sin confirmar** |
| Svelte, clsx, esm-env, Vite (remoto web) | `svelte.txt`, `clsx.txt`, `esm-env.txt`, `vite.txt`: MIT | sólo lo que llega a `remote-ui/dist/` | licencia permisiva | **sin confirmar** (ídem) |
| Catch2 v3.16.1 | BSL-1.0 (sin texto en esta carpeta) | sólo tests; no viaja | no aplica al paquete | no viaja |

Nota para quien revise el paquete: como el ASIO SDK se usa bajo la GPLv3, el paquete lleva también el texto íntegro de esa licencia
(`GPL-3.0.txt`, procedente del antiguo `LICENSE-GPL.md` de la raíz).

