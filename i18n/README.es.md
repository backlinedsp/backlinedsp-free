# Traducciones de BacklineDSP (`i18n/`)

> English version: [README.md](README.md). El idioma de origen es el español; este archivo describe el formato tal como
> existe hoy en el repositorio. Lo que aún no está en el código se marca como **pendiente**.

## Estado (2026-12-09)

- La biblioteca de traducción existe: objetivo `backlinedsp-i18n` (`core/CMakeLists.txt`), cabecera pública
  `core/include/backlinedsp/i18n/I18n.h`, espacio de nombres `backlinedsp::i18n`. La enlaza `backlinedsp-rack`.
- **Estado actual (2026-12-11, WS-344):** la interfaz de escritorio y el remoto leen sus textos de estos catálogos (`app`,
  `remote`, `engine`) en español e inglés; `tools/i18n-check.py` informa de la cobertura exacta. El inglés está publicado en
  `languages.json` (`English`, sin revisor nativo: `official` = false). La ayuda en pantalla (`help`) aún no tiene `en.json`.
- El idioma de arranque es `--lang=<código>` > preferencia guardada (`language` en `ui-prefs.json`) > idioma del sistema >
  `en` > `es`. Se cambia en **Ajustes › Idioma** (la app se reinicia sólo en la interfaz) y en los ajustes del remoto (al
  instante, por dispositivo). La carpeta de usuario `<datos>/i18n` ya la lee la aplicación (`setUserDirectory`).
- Lo que sigue describiendo el resto de este archivo es el formato de los catálogos; los apartados de estado más antiguos
  pueden estar desfasados.

## Estructura de carpetas

| Ruta | Contenido |
|---|---|
| `app/<idioma>.json` | Textos de la aplicación de escritorio (`app.*`). |
| `help/<idioma>.json` | Textos de la ayuda en pantalla (`help.*`), con la clave igual al id de la ayuda. |
| `remote/<idioma>.json` | Textos de la interfaz web del remoto (`remote.*`). Vacía hoy. |
| `engine/<idioma>.json` | Mensajes del motor que un cliente traduce (`engine.*`), con clave por código de aviso o error. |
| `languages.json` | Una entrada por idioma: código BCP 47, nombre nativo, regla `plural`, separador `decimal`, `listAnd`, `spaceBeforePercent` y `official`. |
| `context.json` | Nota para el traductor y clase de ancho de cada clave. No se traduce. |

`languages.json` describe hoy sólo `es` (`"official": true`, `"plural": "es"`, `"decimal": ","`).

## Formato de los archivos

- JSON en UTF-8, una clave por línea, claves ordenadas. `tools/i18n-check.py --fix` ordena y reformatea, y sólo escribe
  dentro de las carpetas `i18n/` de cada edición.
- Las claves son ASCII y siguen la forma `<dominio>.<pantalla>.<elemento>[.<variante>]`, por ejemplo `app.chain.toPa`.
- Variantes reservadas por ADR-0019: `.short` (texto corto para huecos estrechos), `.a11y` (nombre accesible cuando difiere
  del texto visible) y `.noData` (estado sin dato del motor, como en `app.chain.toPa.noData`).
- La ayuda reutiliza sus ids como claves, por ejemplo `help.topbar.cue-prev`.

### Marcadores

- Marcadores con nombre entre llaves: `"Hasta la PA {latency}"`. El código pasa los valores ya formateados (`«2,7 ms»`).
- Las llaves literales se escriben dobles, `{{` y `}}`, como fija el ADR-0019.
- Hay que conservar todos los marcadores del texto español. `i18n-check.py` los compara entre idiomas.

### Plurales

- Sufijos `_one` y `_other` (y `_few` / `_many` cuando hagan falta). Ejemplo de `app/es.json`:
  `app.chain.receives.title_one` = `RECIBE DE · {count} canal`, `title_other` = `RECIBE DE · {count} canales`.
- La biblioteca elige la categoría con el argumento `count`, según la regla que indica `languages.json`.
- Las reglas incorporadas en la biblioteca son `es`, `it`, `pt-PT`, `fr`, `pt-BR`, `en` y `de`. Cualquier otra regla se trata
  como `en`/`de` (uno / otro).
- El comprobador verifica que cada idioma tiene las categorías que necesita su regla.

### Clases de ancho

- `context.json` asigna a cada clave una clase `width` (`chip`, `button-s`, `button`, `tab`, `label`, `title`, según el
  anexo C del ADR-0019). Los valores actuales de `context.json` son `title`, `label`, `button` y `button-s`.
- El comprobador sólo verifica que `note` y `width` son textos. **Todavía no** valida los nombres de las clases.
- La prueba de ajuste (anexo C del ADR-0019: medir cada clave en las tres densidades, para cada idioma oficial y para
  `qps-ploc`) está **pendiente**.

## Comprobar los catálogos (sin compilar)

```bash
python -I tools/i18n-check.py            # salida de texto; código 0 sin errores
python -I tools/i18n-check.py --json     # salida legible por máquina
python -I tools/i18n-check.py --strict   # los avisos también fallan
```

Última ejecución (2026-12-09): `Resultado: OK (0 errores, 9 avisos)`. Los 9 avisos son las claves sin uso indicadas arriba.
El comprobador no ejecuta el producto, ni el build, ni los tests.

## Pseudoidioma `qps-ploc`

La biblioteca genera `qps-ploc` a partir del español: acentos en las vocales ASCII, relleno hasta un +35 % de longitud y
`⟦ ⟧` alrededor de cada texto (`core/src/i18n/I18n.cpp`, alrededor de la línea 626). Sirve para encontrar textos sin
traducir y desbordes. No se publica. Las capturas en este modo se harán con `--lang=qps-ploc`, **pendiente** (WS-295).

## Probar un idioma sin compilar (previsto, WS-295)

El procedimiento previsto, según el ADR-0019 §5, es:

1. Copiar el archivo a `<carpeta de datos>/i18n/<dominio>/<idioma>.json`, con la misma estructura que el repositorio. Un
   archivo ahí sustituye claves o añade un idioma.
2. Arrancar la aplicación con `--lang=<idioma>`.

El paso 1 tiene soporte en la biblioteca (`setUserDirectory`), pero ningún código de producto la llama todavía. El paso 2
no lo lee ningún producto (`--lang=` sólo aparece en un comentario de `I18n.cpp`). No conviene depender de ninguno de los dos
antes de terminar WS-295.

## Reglas para textos nuevos

1. Todo texto visible nuevo entra por una clave en `i18n/<dominio>/es.json`. Nunca se escriben literales en español en código nuevo.
2. Las frases completas se escriben como una sola plantilla con marcadores. No se concatenan fragmentos traducidos.
3. Las mayúsculas se escriben en el texto del catálogo, no con `toUpperCase()` en el código.
4. La clase de ancho de cada clave se anota en `context.json`.
5. Una traducción hecha por agentes necesita la revisión de un hablante nativo con vocabulario de sonido en directo antes
   de ser oficial (ver [GLOSSARY.md](GLOSSARY.md)).

## Relacionado

- ADR-0019 (multi-idioma): decisión, formatos y anexos.
- `i18n/GLOSSARY.md`: vocabulario español–inglés, términos que no se traducen y decisiones abiertas.
- `tools/i18n-check.py`: el comprobador.
