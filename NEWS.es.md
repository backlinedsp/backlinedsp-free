[English](NEWS.md) · Español

# Novedades de BacklineDSP Free 0.10.0-beta.31

BacklineDSP es un host de plugins para sonido en vivo: carga tus plugins VST3 o CLAP (y AU en macOS) en cadenas, con cues, solos,
escucha por auriculares y control desde un móvil o una tablet. Esta versión es una **beta**: funciona, pero aún puede
fallar. Si algo falla, cuéntanoslo.

## Qué es esta beta

La 0.10.0-beta.31 sustituye a la beta.30. Lo principal: **la interfaz ya está en inglés y en español**. Los paquetes de esta
versión **no están firmados**.

## Novedades desde la beta.30

### La interfaz en inglés y en español

- **Ajustes › Idioma** permite elegir inglés o español para toda la interfaz. Al confirmar, sólo se reinicia la interfaz: el
  motor sigue y el audio no se corta. El cambio está bloqueado con el MODO SHOW activo y mientras se guarda, se abre o se crea
  una sesión.
- El remoto web tiene su propia fila de idioma. Cambia al instante y sólo en ese dispositivo. También puedes abrir el
  remoto con `?lang=en` (o `?lang=es`) en la dirección.
- Al arrancar por primera vez, la aplicación usa el idioma de tu sistema si es inglés o español; si tu sistema está en otro
  idioma, arranca en inglés. Puedes forzar uno con `--lang=en` o `--lang=es` en la línea de comandos.
- Las ayudas del botón «?», la hoja de tipos de nodo de la Cadena, los menús, los avisos y los mensajes del motor (carga de
  sesión, errores de dispositivo, motivo de un corte de audio, medida de latencia) siguen el idioma de la interfaz.
- Una sesión nueva se llama «Sin título» en español y «Untitled» en inglés, y lo mismo los demás nombres por defecto que crea
  la aplicación («Canal 3», «Grupo 1», «Plugin nuevo»). Los nombres que ya guardaste son tuyos y no se traducen.
- Los números siguen el idioma: «3,77 ms» en español, «3.77 ms» en inglés. Puedes escribir un valor con coma o con punto en
  cualquier idioma, en el escritorio y en el remoto.
- El inglés **no** lo ha revisado todavía un hablante nativo. Si algo suena raro, cuéntanoslo.

### Arreglos

- Un valor de fader escrito con coma y leído por un lector de pantalla («−3,5») se leía como «−3»; ahora se lee completo. Un
  texto que no es un número ya no pone el control a 0: se ignora.
- Algunos nombres accesibles con tilde («Añadir plugin», «Función bloqueada») llegaban mal codificados a los lectores de
  pantalla; ahora llegan bien.
- En macOS, «Salir» desde el Dock y el apagado del equipo ya avisan de los cambios sin guardar, como Archivo › Salir.
  Todavía sin probar en un Mac.

## Licencia: AGPLv3

BacklineDSP Free está bajo la **GNU Affero General Public License v3 (AGPLv3)**. El texto está en [LICENSE](LICENSE). Las
licencias de terceros, incluido el texto de la GPLv3 que sigue aplicando al ASIO SDK, están en
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Límites conocidos

- **Paquetes sin firmar.** Windows (SmartScreen) o macOS pueden mostrar un aviso al instalar. Es lo esperado en una beta sin
  firmar.
- **Interfaz de audio.** Esta versión no se ha probado con una interfaz de audio real. Los cortes, la latencia y la
  recuperación tras perder la interfaz hay que confirmarlos en tu propio equipo.
- **Inglés.** Sin revisión de un hablante nativo. Los atajos de teclado Alt+letra de la barra de menús siguen siendo los
  del español también en inglés.
- **Manual.** El manual sigue sólo en español.
- **macOS.** Esta versión no se ha probado en un Mac.

## Dónde escribir

Si algo no funciona como se describe, escribe a **soporte@backlinedsp.com** con el texto exacto del aviso, la hora y lo que
estabas haciendo. Si puedes, adjunta el informe de diagnóstico (capítulo 7 del manual).
