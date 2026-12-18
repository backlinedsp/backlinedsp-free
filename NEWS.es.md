[English](NEWS.md) · Español

# Novedades de BacklineDSP Free 0.10.0-beta.32

BacklineDSP es un host de plugins para sonido en vivo: carga tus plugins VST3 o CLAP (y AU en macOS) en cadenas, con cues, solos,
escucha por auriculares y control desde un móvil o una tablet. Esta versión es una **beta**: funciona, pero aún puede
fallar. Si algo falla, cuéntanoslo.

## Qué es esta beta

La 0.10.0-beta.32 sustituye a la beta.31. Es una versión pequeña, con tres arreglos. Los paquetes de esta versión **no están
firmados**.

## Novedades desde la beta.31

### Arreglos

- **Pantalla de plugin:** un toque en la pista de un parámetro ya no mueve el valor. Sólo el mando agarra y se arrastra, sin
  salto. La rueda mueve el 1 % por muesca (0,1 % con Mayús) o un paso en los parámetros discretos, y un doble clic sobre el
  mando lo devuelve a su valor por defecto. Un interruptor conmuta al tocar su mando.
- **Los atajos de la barra de menús siguen el idioma.** En inglés las teclas de acceso son Alt+F, V, A y H; en español no
  cambian.
- **Guardar ya no falla si el archivo acaba de escribirse.** En Windows, un antivirus o el indexador podían retener un
  instante el archivo y hacer fallar el guardado de la sesión o de una preferencia; ahora se reintenta unas décimas de
  segundo antes de dar el error.

## Licencia: AGPLv3

BacklineDSP Free está bajo la **GNU Affero General Public License v3 (AGPLv3)**. El texto está en [LICENSE](LICENSE). Las
licencias de terceros, incluido el texto de la GPLv3 que sigue aplicando al ASIO SDK, están en
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Límites conocidos

- **Paquetes sin firmar.** Windows (SmartScreen) o macOS pueden mostrar un aviso al instalar. Es lo esperado en una beta sin
  firmar.
- **Interfaz de audio.** Esta versión no se ha probado con una interfaz de audio real. Los cortes, la latencia y la
  recuperación tras perder la interfaz hay que confirmarlos en tu propio equipo.
- **Inglés.** Sin revisión de un hablante nativo.
- **Manual.** El manual sigue sólo en español.
- **macOS.** Esta versión no se ha probado en un Mac.

## Dónde escribir

Si algo no funciona como se describe, escribe a **soporte@backlinedsp.com** con el texto exacto del aviso, la hora y lo que
estabas haciendo. Si puedes, adjunta el informe de diagnóstico (capítulo 7 del manual).
