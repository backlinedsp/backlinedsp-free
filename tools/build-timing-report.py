#!/usr/bin/env python3
"""Informe de tiempos del build y de la suite (WS-138).

Entradas (todas opcionales; se combinan en un solo informe):
  --build-log <log>   salida de `tools/build.sh --timing` (cl -Bt+ y -clp:PerformanceSummary de MSBuild)
  --ctest-log <log>   salida de ctest con líneas «Test #N: nombre ... Passed 0.02 sec»
  --tests-json <json> salida de `ctest --show-only=json-v1` para atribuir cada test a su ejecutable
  --build-dir <dir>   carpeta de build para atribuir los archivos a objetivos (build/win-msvc)
  --top <n>           cuántos archivos mostrar (por defecto 20)

Uso:
  tools/build.sh --no-test --clean --timing > build.log 2>&1
  ctest --preset win-msvc -C Release --show-only=json-v1 > tests.json
  python tools/build-timing-report.py --build-log build.log --ctest-log suite.log --tests-json tests.json
"""
import argparse
import collections
import json
import os
import re
import sys

TIME_RE = re.compile(r"time\(.*?\\(c1xx|c2|c1|link)\.dll\)=([0-9.]+)s .*\[([^\]]+)\]\s*$")
CTEST_RE = re.compile(r"Test\s+#(\d+):\s+(.*?)\s+\.{2,}\s*(\*\*\*.*?|Passed|Failed|Skipped|\(Skipped\)|Not Run|Timeout)?\s*([0-9.]+) sec\s*$")
CTEST_RE2 = re.compile(r"Test\s+#(\d+):\s+(.*?)\s+\.{2,}(.*?)\s+([0-9.]+) sec\s*$")
SUMMARY_HEAD = re.compile(r"^\s*(Project|Target|Task) Performance Summary:")
SUMMARY_LINE = re.compile(r"^\s+([0-9]+) ms\s+(.+?)\s+([0-9]+) calls?")


def map_sources_to_targets(build_dir):
    """source normalizado -> nombre del proyecto (.vcxproj), leyendo los <ClCompile Include=...> del árbol de build."""
    mapping = {}
    for root, _dirs, files in os.walk(build_dir):
        for fn in files:
            if not fn.endswith(".vcxproj"):
                continue
            proj = fn[:-len(".vcxproj")]
            path = os.path.join(root, fn)
            try:
                text = open(path, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            for inc in re.findall(r'<ClCompile Include="([^"]+)"', text):
                mapping.setdefault(os.path.normpath(inc), proj)
    return mapping


def build_report(path, top, build_dir=None):
    per_file = collections.defaultdict(lambda: collections.defaultdict(float))
    summaries = collections.defaultdict(list)
    section = None
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = TIME_RE.search(line.rstrip("\r\n"))
            if m:
                per_file[os.path.normpath(m.group(3))][m.group(1)] += float(m.group(2))
                continue
            h = SUMMARY_HEAD.match(line)
            if h:
                section = h.group(1)
                continue
            if section:
                s = SUMMARY_LINE.match(line)
                if s:
                    summaries[section].append((int(s.group(1)), s.group(2).strip(), int(s.group(3))))
                elif line.strip() and not line.startswith(" "):
                    section = None
    out = []
    total_cl = sum(sum(v.values()) for v in per_file.values())
    out.append(f"== Compilación por archivo ({len(per_file)} archivos; suma de cl c1xx+c2 = {total_cl:.0f} s de CPU) ==")
    ranked = sorted(per_file.items(), key=lambda kv: -sum(kv[1].values()))
    for p, v in ranked[:top]:
        out.append(f"{sum(v.values()):8.1f} s  (frontend {v.get('c1xx', 0):.1f} + backend {v.get('c2', 0):.1f})  {p}")
    # Suma por carpeta/objetivo aproximada (primera carpeta distinta de la raíz del repo).
    by_dir = collections.defaultdict(float)
    for p, v in per_file.items():
        parts = p.replace("\\", "/").split("/")
        key = "/".join(parts[parts.index("sound-flow-workstage") + 1:][:3]) if "sound-flow-workstage" in parts else "/".join(parts[-3:-1])
        by_dir[key] += sum(v.values())
    out.append("")
    out.append("== CPU de compilación por carpeta (3 niveles) ==")
    for k, t in sorted(by_dir.items(), key=lambda kv: -kv[1])[:25]:
        out.append(f"{t:8.1f} s  {k}")
    if build_dir:
        mapping = map_sources_to_targets(build_dir)
        by_proj = collections.defaultdict(lambda: [0, 0.0])
        for p, v in per_file.items():
            e = by_proj[mapping.get(p, "(sin proyecto)")]
            e[0] += 1
            e[1] += sum(v.values())
        out.append("")
        out.append("== Compilación por objetivo (sin /MP cada proyecto compila sus archivos en serie: la suma es su mínimo de pared) ==")
        for proj, (n, t) in sorted(by_proj.items(), key=lambda kv: -kv[1][1]):
            out.append(f"{t:8.1f} s  {n:4d} archivos  {proj}")
    for name in ("Project", "Target", "Task"):
        if summaries[name]:
            out.append("")
            out.append(f"== MSBuild: {name} Performance Summary (tiempo inclusivo, ms) ==")
            for ms, label, calls in sorted(summaries[name], reverse=True)[:25]:
                out.append(f"{ms / 1000:8.1f} s  {label}  ({calls} llamadas)")
    return "\n".join(out)


def ctest_report(path, json_path, top):
    times = {}
    names = {}
    status = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = CTEST_RE2.search(line.rstrip("\r\n"))
            if m:
                n = int(m.group(1))
                names[n] = m.group(2).strip()
                times[n] = float(m.group(4))
                status[n] = m.group(3).strip()
    exe_of = {}
    if json_path:
        with open(json_path, encoding="utf-8") as f:
            data = json.load(f)
        for i, t in enumerate(data.get("tests", []), start=1):
            cmd = t.get("command") or [""]
            exe_of[t["name"]] = os.path.basename(cmd[0])
    per_exe = collections.defaultdict(lambda: [0, 0.0, 0])
    unknown = 0
    for n, t in times.items():
        exe = exe_of.get(names[n], "(desconocido)")
        if exe == "(desconocido)":
            unknown += 1
        e = per_exe[exe]
        e[0] += 1
        e[1] += t
        if "Skipped" in status[n]:
            e[2] += 1
    out = [f"== Suite: {len(times)} tests, {sum(times.values()):.0f} s de suma de tests (sin contar el arranque por test) =="]
    out.append("== Tiempo por ejecutable de test ==")
    for exe, (n, t, sk) in sorted(per_exe.items(), key=lambda kv: -kv[1][1]):
        out.append(f"{t:8.1f} s  {n:5d} tests ({sk} omitidos)  {exe}")
    if unknown:
        out.append(f"(aviso: {unknown} tests sin ejecutable conocido; pasa --tests-json)")
    out.append("")
    out.append(f"== {top} tests más lentos ==")
    for n, t in sorted(times.items(), key=lambda kv: -kv[1])[:top]:
        out.append(f"{t:8.1f} s  #{n} {names[n]}  [{exe_of.get(names[n], '?')}]")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build-log")
    ap.add_argument("--ctest-log")
    ap.add_argument("--tests-json")
    ap.add_argument("--build-dir", help="carpeta de build (para atribuir cada archivo a su objetivo leyendo los .vcxproj)")
    ap.add_argument("--top", type=int, default=20)
    a = ap.parse_args()
    if not (a.build_log or a.ctest_log):
        ap.error("indica --build-log y/o --ctest-log")
    parts = []
    if a.build_log:
        parts.append(build_report(a.build_log, a.top, a.build_dir))
    if a.ctest_log:
        parts.append(ctest_report(a.ctest_log, a.tests_json, a.top))
    sys.stdout.reconfigure(encoding="utf-8")
    print("\n\n".join(parts))


if __name__ == "__main__":
    main()
