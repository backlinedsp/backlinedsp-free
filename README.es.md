[English](README.md) · Español

# BacklineDSP Free

Host de plugins gratuito y de código abierto, en tiempo real, para sonido en vivo: un rack de canales con cadenas de plugins (VST3, AU y CLAP), cues
con recall por MIDI, modo SHOW y control remoto desde el móvil o la tablet. Pensado para ratón y pantalla táctil, y para
el uso en directo.

![Vista Rack de BacklineDSP Free: cinco canales con sus plugins, faders y medidores](docs/screenshots/rack-es.png)

**Estado: beta.** Se usa y se prueba, pero todavía puede cambiar y tener fallos. Importa tus sesiones con cuidado y guarda
copias antes de un directo. Existirá una edición de pago; esta edición, **BacklineDSP Free**, es gratuita y de código abierto.

## Qué incluye la edición Free

- Canales y plugins sin límite de cantidad, con cadenas en serie, paralelos, envíos, sidechain y sumas.
- Vista Rack y vista Cadena, editor de plugin propio y ajustes por canal.
- Cues con recall por MIDI, modo SHOW que bloquea los cambios peligrosos y botón de pánico.
- Sesiones guardadas y cargadas (`.backline`); las sesiones antiguas `.wstage` se importan.
- Un cliente de control remoto (web) conectado a la vez.
- Windows y macOS.

## Capturas

<table>
  <tr>
    <td width="70%" valign="top">
      <img src="docs/screenshots/plugin-es.png" alt="Pantalla de plugin: el editor propio del plugin dentro de la aplicación, con la cadena del canal a la izquierda."><br>
      <sub>Pantalla de plugin: el editor propio del plugin dentro de la aplicación, con la cadena del canal a la izquierda.</sub>
    </td>
    <td width="30%" rowspan="2" valign="top" align="center">
      <img src="docs/screenshots/remote-es.png" alt="El remoto web en un móvil: faders, mute y solo."><br>
      <sub>El remoto web en un móvil: faders, mute y solo.</sub>
    </td>
  </tr>
  <tr>
    <td valign="top">
      <img src="docs/screenshots/chain-es.png" alt="Vista Cadena: dos plugins en paralelo, un sidechain desde otro canal y envíos a buses."><br>
      <sub>Vista Cadena: dos plugins en paralelo, un sidechain desde otro canal y envíos a buses.</sub>
    </td>
  </tr>
</table>

## Documentación

- [Manual de usuario](docs/manual/README.md): instalación, primer sonido, plugins y cadenas, cues, SHOW, remoto,
  atajos, problemas frecuentes y límites de la edición.
- [Aviso legal](DISCLAIMER.md) y [términos de uso](TERMS.md).
- [Avisos de terceros](THIRD_PARTY_NOTICES.md): las licencias de las bibliotecas que se incluyen.

## Compilar

Hace falta **CMake 3.25 o superior**, Git, una conexión a internet en el primer `configure` (las dependencias con versión
fija se descargan solas con `FetchContent`) y Python 3 para empaquetar. El primer build tarda un buen rato porque compila JUCE.

### Windows

Visual Studio 2022 (o sus Build Tools) con la carga de trabajo de C++ y el SDK de Windows.

```text
cmake --preset win-msvc
cmake --build --preset win-msvc
ctest --preset win-msvc
```

Con `bash tools/build.sh --preset win-msvc` se hacen los tres pasos con un candado (para no compilar dos veces a la vez) y una
guarda de memoria libre. Los ejecutables quedan en `build/win-msvc/`.

### macOS

Xcode 15 o superior (la aplicación completa, no solo las Command Line Tools). Destino mínimo: macOS 13.3.

```text
cmake --preset mac-clang
cmake --build --preset mac-clang
```

### Remoto web

El control remoto (`remote-ui/`) necesita Node 22 o superior. Se construye con `-DBACKLINEDSP_BUILD_REMOTE_UI=ON`.

### Paquetes

`bash tools/package.sh --preset win-msvc` genera el `.zip` portable (y el instalador si tienes Inno Setup 6);
`bash tools/package.sh --preset mac-clang` genera el `.dmg`. Los paquetes que se compilan así no están firmados.

## Estructura

| Carpeta | Contenido |
|---|---|
| `core/` | motor: audio, grafo, alojamiento de plugins, sesiones, cues, protocolo e interfaz |
| `free/` | la aplicación BacklineDSP Free |
| `remote-ui/` | el remoto web |
| `i18n/` | catálogos de idiomas |
| `cmake/`, `third_party/` | dependencias y módulos de CMake |
| `tools/` | scripts de compilación y empaquetado |
| `docs/manual/` | el manual |

## Hoja de ruta

- [x] Rack de canales con cadenas de plugins (VST3, AU y CLAP)
- [x] Cues con recall por MIDI y modo SHOW
- [x] Control remoto desde un teléfono o una tableta
- [x] Instaladores para Windows y macOS
- [ ] Una interfaz nueva, más clara y cómoda en el escenario
- [ ] Soporte para extensiones hechas por la comunidad

¿Ideas? Escribe a **soporte@backlinedsp.com**.

## Licencia

BacklineDSP Free se publica bajo la **GNU Affero General Public License v3.0 (AGPLv3)**. El texto completo está en el archivo
de licencia de la raíz del repositorio. Las bibliotecas de terceros conservan sus licencias, recogidas en
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Soporte

Escribe a **soporte@backlinedsp.com**. Antes de avisar de un fallo, mira el capítulo de problemas frecuentes del manual.
