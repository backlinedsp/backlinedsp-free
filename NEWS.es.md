[English](NEWS.md) · Español

# Novedades de BacklineDSP Free 0.10.0-beta.33

BacklineDSP es un host de plugins para sonido en vivo: carga tus plugins VST3 o CLAP (y AU en macOS) en cadenas, con cues, solos,
escucha por auriculares y control desde un móvil o una tablet. Esta versión es una **beta**: funciona, pero aún puede
fallar. Si algo falla, cuéntanoslo.

## Qué es esta beta

La 0.10.0-beta.33 sustituye a la beta.32. Es una versión pequeña, con tres arreglos, y es la **candidata a la 0.10.0**: si su
prueba sale limpia, el mismo código se publicará como 0.10.0. Los paquetes de esta versión **no están firmados**.

## Novedades desde la beta.32

### Arreglos

- **El OSC vuelve a intentar abrir su puerto.** Si al cargar la sesión el puerto OSC estaba ocupado por otro programa,
  reaplicar los mismos ajustes no lo reintentaba; ahora sí.
- **Barra de MODO SHOW de la Cadena.** El rótulo de latencia recupera los dos puntos («LATENCIA DEL CANAL: 1,2 ms»). Fuera de
  MODO SHOW la línea no cambia.
- **Tarjeta de plugin.** El motivo de un aviso ya no puede quedar con un carácter cortado al recortarse.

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
