# BacklineDSP translations (`i18n/`)

> Versión en español: [README.es.md](README.es.md). The source language is Spanish; this file describes the format as it
> exists in the repository today. Anything not yet in the code is marked **pending**.

## Status (2026-12-09)

- The translation library exists: target `backlinedsp-i18n` (`core/CMakeLists.txt`), public header
  `core/include/backlinedsp/i18n/I18n.h`, namespace `backlinedsp::i18n`. It is linked by `backlinedsp-rack`.
- **Current state (2026-12-11, WS-344):** the desktop interface and the remote read their texts from these catalogs
  (`app`, `remote`, `engine`) in Spanish and English; `tools/i18n-check.py` reports the exact coverage. English is published
  in `languages.json` (`English`, no native reviewer: `official` = false). The on-screen help (`help`) has no `en.json` yet.
- The startup language is `--lang=<code>` > saved preference (`language` in `ui-prefs.json`) > system language > `en` >
  `es`. It is changed in **Settings › Language** (only the interface restarts) and in the remote's settings (instantly, per
  device). The user folder `<data>/i18n` is already read by the app (`setUserDirectory`).
- The rest of this file describes the catalog format; the older status sections may be out of date.

## Folder layout

| Path | Content |
|---|---|
| `app/<language>.json` | Texts of the desktop app (`app.*`). |
| `help/<language>.json` | Texts of the in-app help (`help.*`), keyed by the help id. |
| `remote/<language>.json` | Texts of the remote web UI (`remote.*`). Empty today. |
| `engine/<language>.json` | Messages from the engine that a client translates (`engine.*`), keyed by notice or error code. |
| `languages.json` | One entry per language: BCP 47 code, native name, `plural` rule, `decimal` separator, `listAnd`, `spaceBeforePercent`, `official`. |
| `context.json` | Note for the translator and width class for each key. Not translated. |

`languages.json` today describes only `es` (`"official": true`, `"plural": "es"`, `"decimal": ","`).

## File format

- JSON, UTF-8, one key per line, keys sorted. `tools/i18n-check.py --fix` sorts and reformats, and only writes under
  the `i18n/` folders of each edition.
- Keys are ASCII and use the form `<domain>.<screen>.<element>[.<variant>]`, for example `app.chain.toPa`.
- Variants reserved by ADR-0019: `.short` (short text for narrow slots), `.a11y` (accessible name when it differs from the
  visible text), `.noData` (state without engine data, as in `app.chain.toPa.noData`).
- The help reuses its ids as keys, for example `help.topbar.cue-prev`.

### Placeholders

- Named placeholders in braces: `"Hasta la PA {latency}"`. The caller passes already formatted values (`«2,7 ms»`).
- Literal braces are written doubled, `{{` and `}}`, as set in ADR-0019.
- Keep every placeholder that the Spanish text has. `i18n-check.py` compares them between languages.

### Plurals

- Suffixes `_one` and `_other` (and `_few` / `_many` when needed). Example from `app/es.json`:
  `app.chain.receives.title_one` = `RECIBE DE · {count} canal`, `title_other` = `RECIBE DE · {count} canales`.
- The library chooses the category from the `count` argument, using the rule named in `languages.json`.
- The rules built into the library are `es`, `it`, `pt-PT`, `fr`, `pt-BR`, `en` and `de`. Any other rule is handled like
  `en`/`de` (one / other).
- The checker verifies that each language has the categories its rule needs.

### Width classes

- `context.json` gives each key a `width` class (`chip`, `button-s`, `button`, `tab`, `label`, `title`, from ADR-0019
  annex C). The current values in `context.json` are `title`, `label` and `button`/`button-s`.
- The checker only checks that `note` and `width` are strings. It does **not** check the class names yet.
- The fit test (ADR-0019 annex C: measure each key in the three densities, for every official language and `qps-ploc`) is
  **pending**.

## Checking the catalogs (no build needed)

```bash
python -I tools/i18n-check.py            # text output; exit 0 without errors
python -I tools/i18n-check.py --json     # machine-readable output
python -I tools/i18n-check.py --strict   # warnings also fail
```

Last run (2026-12-09): `Resultado: OK (0 errores, 9 avisos)`. The 9 warnings are the unused keys listed above. The checker
does not run the product, the build or the tests.

## Pseudo-language `qps-ploc`

The library generates `qps-ploc` from the Spanish text: accents on ASCII vowels, padding up to about +35 % length, and
`⟦ ⟧` around each text (`core/src/i18n/I18n.cpp`, around line 626). It is for finding untranslated text and overflow. It is
not published. Captures in this mode are planned with `--lang=qps-ploc`, which is **pending** (WS-295).

## Testing a language without compiling (planned, WS-295)

The planned procedure, per ADR-0019 §5, is:

1. Copy the file to `<data folder>/i18n/<domain>/<language>.json`, with the same structure as in the repository. A file
   there overrides keys or adds a language.
2. Start the app with `--lang=<language>`.

Step 1 has library support (`setUserDirectory`) but no product code calls it yet. Step 2 is not parsed by any product yet
(`--lang=` only appears in a comment in `I18n.cpp`). Do not rely on either step before WS-295 is done.

## Rules for new text

1. Every new visible text enters through a key in `i18n/<domain>/es.json`. Never write Spanish literals in new code.
2. Write whole sentences as one template with placeholders. Do not join translated fragments.
3. Write uppercase letters in the catalog text, not with `toUpperCase()` in code.
4. Put the width class of each key in `context.json`.
5. A translation made by agents needs review by a native speaker with live-sound vocabulary before it is official
   (see [GLOSSARY.md](GLOSSARY.md)).

## Related

- ADR-0019 (multi-language): decision, formats and annexes.
- `i18n/GLOSSARY.md`: Spanish–English vocabulary, terms that are not translated, and open decisions.
- `tools/i18n-check.py`: the checker.
