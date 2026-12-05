#!/usr/bin/env python3
"""Genera los temas de Workstage desde su fuente única `tools/themes/themes.json` (WS-116 b).

Salidas (se versionan; `--check` falla si no están al día):
  - core/ui/include/backlinedsp/ui/ThemeData.generated.h   datos constexpr para el escritorio (sin JUCE)
  - remote-ui/src/themes.generated.css                    variables CSS por tema para el remoto
  - remote-ui/src/lib/themes.generated.ts                 los mismos datos en TypeScript (selector y tests)

Uso: python tools/gen-themes.py [--check]
Sin dependencias: sólo la biblioteca estándar.
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "tools" / "themes" / "themes.json"
OUT_H = ROOT / "core" / "ui" / "include" / "backlinedsp" / "ui" / "ThemeData.generated.h"
OUT_CSS = ROOT / "remote-ui" / "src" / "themes.generated.css"
OUT_TS = ROOT / "remote-ui" / "src" / "lib" / "themes.generated.ts"

# Orden de los temas = orden de `enum class ThemeMode` en ThemeTokens.h.
ORDER = ["dark", "light", "estudio", "escenario", "consola"]
# Orden de los campos de `TokenSet` en DesignTokens.h.
TOKEN_NAMES = ["bg", "surface", "surface2", "surface3", "line", "lineStrong", "fg", "fg2", "fg3", "accent", "onAccent",
               "accentText", "accentTint", "ok", "okText", "danger", "dangerText", "dangerFill", "onDanger", "bypass",
               "onBypass", "bypassText", "lock", "onLock", "lockText", "meterTrack", "meterWarn"]
# Orden de los campos de `Palette` (v1) en ThemeTokens.h y el token v2 sucesor (kCompatMap; meterAmber lee meterWarn).
LEGACY = [("background", "bg"), ("surface", "surface"), ("surfaceRaised", "surface3"), ("outline", "lineStrong"),
          ("textPrimary", "fg"), ("textSecondary", "fg2"), ("textOnAccent", "onAccent"), ("selection", "accent"),
          ("bypass", "bypass"), ("safe", "lock"), ("mute", "dangerFill"), ("solo", "accent"),
          ("meterBackground", "meterTrack"), ("meterGreen", "ok"), ("meterAmber", "meterWarn"), ("meterRed", "danger"),
          ("warning", "bypass")]

HEX = re.compile(r"^#[0-9a-f]{6}$")


def kebab(name):
    return re.sub(r"([A-Z])", lambda m: "-" + m.group(1).lower(), name).replace("surface2", "surface-2").replace(
        "surface3", "surface-3").replace("fg2", "fg-2").replace("fg3", "fg-3")


def argb(h):
    return "0xFF" + h[1:].upper()


def load():
    data = json.loads(SOURCE.read_text(encoding="utf-8"))
    fields = data["finishFields"]
    by_id = {t["id"]: t for t in data["themes"]}
    if sorted(by_id) != sorted(ORDER):
        raise SystemExit(f"themes.json debe tener exactamente los temas {ORDER}")
    themes = [by_id[i] for i in ORDER]
    for t in themes:
        missing = [n for n in TOKEN_NAMES if n not in t["tokens"]]
        extra = [n for n in t["tokens"] if n not in TOKEN_NAMES]
        if missing or extra:
            raise SystemExit(f"{t['id']}: tokens que faltan {missing}, sobran {extra}")
        for n, v in t["tokens"].items():
            if not HEX.match(v):
                raise SystemExit(f"{t['id']}.{n}: «{v}» no es #rrggbb en minúsculas")
        if len(t["channels"]) != 12 or len(t["families"]) != 8:
            raise SystemExit(f"{t['id']}: hacen falta 12 canales y 8 familias")
        for v in t["channels"] + t["families"]:
            if not HEX.match(v):
                raise SystemExit(f"{t['id']}: color «{v}» no es #rrggbb en minúsculas")
        if sorted(t["finish"]) != sorted(fields):
            raise SystemExit(f"{t['id']}: campos de acabado distintos de finishFields")
    return fields, themes


def gen_header(fields, themes):
    o = ["// GENERADO por tools/gen-themes.py desde tools/themes/themes.json. NO EDITAR A MANO (WS-116 b).",
         "// Datos puros (sin JUCE ni otros encabezados): `ThemeTokens.h` y `DesignTokens.h` los convierten en `Palette`,",
         "// `TokenSet` y `Finish`. El orden de los temas es el de `enum class ThemeMode`.",
         "#pragma once", "", "#include <cstdint>", "", "namespace backlinedsp::ui::gen", "{",
         f"inline constexpr int kThemeCount = {len(themes)};",
         f"inline constexpr int kTokenCount = {len(TOKEN_NAMES)};",
         f"inline constexpr int kLegacyCount = {len(LEGACY)};",
         f"inline constexpr int kFinishCount = {len(fields)};", ""]
    o.append("inline constexpr const char* kThemeIds[kThemeCount] = {" + ", ".join(f'"{t["id"]}"' for t in themes) + "};")
    o.append("inline constexpr const char* kThemeLabels[kThemeCount] = {" +
             ", ".join(f'"{t["label"]}"' for t in themes) + "};")
    o.append("inline constexpr const char* kTokenNames[kTokenCount] = {" +
             ", ".join(f'"{n}"' for n in TOKEN_NAMES) + "};")
    o.append("inline constexpr const char* kFinishNames[kFinishCount] = {" +
             ", ".join(f'"{n}"' for n in fields) + "};")
    o.append("")
    o.append("// 27 tokens por tema, en el orden de kTokenNames (= campos de TokenSet).")
    o.append("inline constexpr std::uint32_t kTokens[kThemeCount][kTokenCount] = {")
    for t in themes:
        o.append("    {" + ", ".join(argb(t["tokens"][n]) for n in TOKEN_NAMES) + "},  // " + t["id"])
    o.append("};")
    o.append("")
    o.append("// Campos de `Palette` (v1) derivados con el mapa de compatibilidad (anexo C del documento de identidad v3).")
    o.append("inline constexpr std::uint32_t kLegacyPalette[kThemeCount][kLegacyCount] = {")
    for t in themes:
        o.append("    {" + ", ".join(argb(t["tokens"][src]) for _, src in LEGACY) + "},  // " + t["id"])
    o.append("};")
    o.append("")
    o.append("inline constexpr std::uint32_t kChannelColours[kThemeCount][12] = {")
    for t in themes:
        o.append("    {" + ", ".join(argb(c) for c in t["channels"]) + "},  // " + t["id"])
    o.append("};")
    o.append("inline constexpr std::uint32_t kFamilyColours[kThemeCount][8] = {")
    for t in themes:
        o.append("    {" + ", ".join(argb(c) for c in t["families"]) + "},  // " + t["id"])
    o.append("};")
    o.append("")
    o.append("// Reglas de acabado por tema, en el orden de kFinishNames (0 en un radio = el de la densidad).")
    o.append("inline constexpr int kFinish[kThemeCount][kFinishCount] = {")
    for t in themes:
        o.append("    {" + ", ".join(str(t["finish"][f]) for f in fields) + "},  // " + t["id"])
    o.append("};")
    o.append("} // namespace backlinedsp::ui::gen")
    return "\n".join(o) + "\n"


def css_block(selector, t, fields):
    o = [f"{selector} {{", f"  color-scheme: {t['scheme']};"]
    for n in TOKEN_NAMES:
        o.append(f"  --{kebab(n)}: {t['tokens'][n]};")
    for i, c in enumerate(t["channels"]):
        o.append(f"  --channel-{i + 1}: {c};")
    for i, c in enumerate(t["families"]):
        o.append(f"  --family-{i}: {c};")
    f = t["finish"]
    o.append(f"  --finish-card-border: {f['cardBorderPx']}px;")
    o.append(f"  --finish-card-border-color: {'var(--line-strong)' if f['cardBorderPx'] >= 2 else 'var(--line)'};")
    o.append(f"  --finish-control-border-color: {'var(--line-strong)' if f['controlBorderStrong'] else 'var(--line)'};")
    if f["meterSegmented"] and f["meterSegPx"] > 0:
        seg, gap = f["meterSegPx"], f["meterGapPx"]
        o.append(f"  --finish-meter-grid: repeating-linear-gradient(to top, transparent 0, transparent {seg}px, "
                 f"var(--meter-track) {seg}px, var(--meter-track) {seg + gap}px);")
    else:
        o.append("  --finish-meter-grid: none;")
    o.append(f"  --finish-control-border: {f['controlBorderPx']}px;")
    o.append(f"  --finish-relief: {f['reliefPct'] / 100:g};")
    o.append(f"  --finish-value-scale: {f['valueScalePct'] / 100:g};")
    o.append(f"  --finish-meter-seg: {f['meterSegPx']}px;")
    o.append(f"  --finish-meter-gap: {f['meterGapPx']}px;")
    o.append(f"  --finish-fill: {'var(--fg-2)' if f['neutralFill'] else 'var(--accent)'};")
    if f["radiusCard"]:
        o.append(f"  --radius: {f['radiusCard']}px;")
    if f["radiusStrip"]:
        o.append(f"  --radius-strip: {f['radiusStrip']}px;")
    o.append("}")
    return "\n".join(o)


def gen_css(fields, themes):
    o = ["/* GENERADO por tools/gen-themes.py desde tools/themes/themes.json. NO EDITAR A MANO (WS-116 b).",
         "   Variables de color, canal, familia y acabado de los cinco temas. Se importa después de `theme.css`, que",
         "   aporta métricas y tipografía; el tema se elige con `data-theme` en <html> (`src/lib/appearance.ts`). */", ""]
    for t in themes:
        sel = ":root, :root[data-theme='dark']" if t["id"] == "dark" else f":root[data-theme='{t['id']}']"
        o.append(css_block(sel, t, fields))
        o.append("")
    return "\n".join(o)


def gen_ts(fields, themes):
    o = ["// GENERADO por tools/gen-themes.py desde tools/themes/themes.json. NO EDITAR A MANO (WS-116 b).",
         "// Los cinco temas del remoto con los mismos datos que el escritorio (`ThemeData.generated.h`).", "",
         "export type ThemeId = " + " | ".join(f"'{t['id']}'" for t in themes) + ";",
         "export const THEME_IDS: ThemeId[] = [" + ", ".join(f"'{t['id']}'" for t in themes) + "];",
         "export const TOKEN_NAMES = [" + ", ".join(f"'{n}'" for n in TOKEN_NAMES) + "] as const;",
         "export type TokenName = (typeof TOKEN_NAMES)[number];", "",
         "export interface ThemeSpec {",
         "  label: string;",
         "  scheme: 'dark' | 'light';",
         "  tokens: Record<TokenName, string>;",
         "  channels: string[];",
         "  families: string[];",
         "  finish: Record<string, number>;",
         "}", "", "export const THEMES: Record<ThemeId, ThemeSpec> = {"]
    for t in themes:
        o.append(f"  {t['id']}: {{")
        o.append(f"    label: {json.dumps(t['label'], ensure_ascii=False)},")
        o.append(f"    scheme: '{t['scheme']}',")
        o.append("    tokens: {")
        for n in TOKEN_NAMES:
            o.append(f"      {n}: '{t['tokens'][n]}',")
        o.append("    },")
        o.append("    channels: [" + ", ".join(f"'{c}'" for c in t["channels"]) + "],")
        o.append("    families: [" + ", ".join(f"'{c}'" for c in t["families"]) + "],")
        o.append("    finish: { " + ", ".join(f"{f}: {t['finish'][f]}" for f in fields) + " }")
        o.append("  },")
    o.append("};")
    return "\n".join(o) + "\n"


def main():
    check = "--check" in sys.argv[1:]
    fields, themes = load()
    outputs = {OUT_H: gen_header(fields, themes), OUT_CSS: gen_css(fields, themes), OUT_TS: gen_ts(fields, themes)}
    bad = []
    for path, text in outputs.items():
        current = path.read_text(encoding="utf-8") if path.exists() else None
        if check:
            if current != text:
                bad.append(path)
        elif current != text:
            path.write_text(text, encoding="utf-8", newline="\n")
            print(f"escrito {path.relative_to(ROOT)}")
        else:
            print(f"sin cambios {path.relative_to(ROOT)}")
    if bad:
        for path in bad:
            print(f"DESACTUALIZADO: {path.relative_to(ROOT)} (ejecuta python tools/gen-themes.py)")
        return 1
    if check:
        print("OK: los archivos generados están al día con tools/themes/themes.json")
    return 0


if __name__ == "__main__":
    sys.exit(main())
