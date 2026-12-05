#!/usr/bin/env python3
r"""WS-251: comprueba que ningún archivo del paquete contiene rutas del equipo que lo compiló.

Busca, calculadas al ejecutarse (no un patrón genérico):
  - la raíz del repositorio (--root, por defecto la del script);
  - la carpeta del usuario (USERPROFILE o HOME).
Cada «/» de la ruta casa con «/», «\», «\\» (JSON/mapas de fuentes) o «\/» (JSON), también mezcladas; en Windows también
la forma «/c/...» de MSYS. En ASCII/UTF-8 y en UTF-16LE; sin distinguir mayúsculas en Windows. Una aguja de menos de 8
caracteres se ignora (y se avisa). La coincidencia se cierra con «no le sigue un carácter de nombre» ([A-Za-z0-9_-]): casa la ruta seguida de separador,
espacio, «:», «>», «)», «.», salto de línea (también CRLF), nulo, comilla o fin de datos; no casa la carpeta de un usuario dentro de la
de otro cuyo nombre empieza igual («<usuario>» y «<usuario>-otro») ni «<raíz>-old».

LÍMITES (no detecta): codificación de porcentaje (%2F, %5C), sólo el nombre de usuario sin la carpeta, una ruta partida por un
salto de línea u otro carácter, nombres cortos 8.3, UTF-32, texto comprimido o en base64. UTF-16BE no se busca: en texto ASCII
a veces sale por rebote (la búsqueda LE cae un byte desfasada), sin garantía. El PATH es de confianza: un «python3» falso que
salga con 0 se aceptaría (package.sh lo mitiga con un canario, ver allí).

Uso:  check-build-paths.py [--root <repo>] <archivo|carpeta>...
Salida: 0 sin coincidencias, 1 con alguna, 2 si se usó mal.
Sólo biblioteca estándar.
"""
import argparse
import os
import re
import sys

MIN_NEEDLE = 8
IS_WINDOWS = os.name == "nt"


def msys_to_native(path):
    """/c/Users/x -> C:/Users/x (sólo en Windows)."""
    m = re.match(r"^/([A-Za-z])(/.*)?$", path)
    if IS_WINDOWS and m:
        return m.group(1).upper() + ":" + (m.group(2) or "/")
    return path


def base_forms(path):
    """Devuelve las formas canónicas (con «/») de una ruta; las demás barras las absorbe build_regex."""
    path = os.path.abspath(msys_to_native(path))
    fwd = path.replace("\\", "/").rstrip("/")
    forms = {fwd}
    m = re.match(r"^([A-Za-z]):(/.*)$", fwd)
    if IS_WINDOWS and m:
        forms.add("/" + m.group(1).lower() + m.group(2))
    return forms


SEPARATORS = ["\\\\", "\\/", "/", "\\"]  # doble (JSON, mapas de fuentes), «\/» de JSON, «/» y «\»
NAME_CHARS = b"[A-Za-z0-9_-]"  # un carácter de nombre pegado a la ruta la prolonga: es otra carpeta (-old, otro usuario)


def char_alts(ch, encoding):
    chars = {ch}
    if IS_WINDOWS:
        chars |= {ch.lower(), ch.upper()}
    return [re.escape(c.encode(encoding)) for c in sorted(chars)]


def build_regex(text, encoding):
    parts = []
    for ch in text:
        if ch == "/":
            alts = [re.escape(x.encode(encoding)) for x in SEPARATORS]
        else:
            alts = char_alts(ch, encoding)
        parts.append(alts[0] if len(alts) == 1 else b"(?:" + b"|".join(alts) + b")")
    pad = "A".encode(encoding)[1:]  # b"" en UTF-8; el byte nulo de cada carácter en UTF-16LE
    parts.append(b"(?!" + NAME_CHARS + re.escape(pad) + b")")
    return re.compile(b"".join(parts), re.DOTALL)


def compute_needles(root):
    needles = []  # (etiqueta, texto)
    ignored = []
    sources = [("raíz del repositorio", root)]
    home = os.environ.get("USERPROFILE") or os.environ.get("HOME")
    if home:
        sources.append(("carpeta del usuario", home))
    seen = set()
    for label, path in sources:
        forms = base_forms(path)
        # La longitud se mide sobre la forma con «/» (la más corta): «C:\root» doble no la hace utilizable.
        shortest = min(len(f) for f in forms)
        if shortest < MIN_NEEDLE:
            ignored.append((label, min(forms, key=len)))
            continue
        for form in sorted(forms):
            key = form.lower() if IS_WINDOWS else form
            if key in seen:
                continue
            seen.add(key)
            needles.append((label, form))
    return needles, ignored


def iter_files(paths):
    for p in paths:
        if os.path.isdir(p):
            for dirpath, _dirs, files in os.walk(p):
                for name in sorted(files):
                    yield os.path.join(dirpath, name)
        else:
            yield p


def main(argv):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
        sys.stderr.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description="WS-251: rutas del equipo de compilación en los binarios del paquete")
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument("paths", nargs="*")
    args = ap.parse_args(argv)
    if not args.paths:
        ap.print_usage(sys.stderr)
        print("check-build-paths: falta al menos un archivo o carpeta", file=sys.stderr)
        return 2
    for p in args.paths:
        if not os.path.exists(p):
            print("check-build-paths: no existe %s" % p, file=sys.stderr)
            return 2

    needles, ignored = compute_needles(args.root)
    for label, form in ignored:
        print("AVISO: aguja ignorada por corta (<%d caracteres) [%s]: %r" % (MIN_NEEDLE, label, form), file=sys.stderr)
    if not needles:
        print("check-build-paths: no hay ninguna aguja utilizable; no se puede comprobar nada", file=sys.stderr)
        return 2

    regexes = []
    for label, form in needles:
        regexes.append((label, form, "ASCII/UTF-8", build_regex(form, "utf-8")))
        regexes.append((label, form, "UTF-16LE", build_regex(form, "utf-16-le")))

    findings = 0
    scanned = 0
    for path in iter_files(args.paths):
        try:
            with open(path, "rb") as fh:
                data = fh.read()
        except OSError as exc:
            print("check-build-paths: no se pudo leer %s: %s" % (path, exc), file=sys.stderr)
            return 2
        scanned += 1
        hits = {}  # (desplazamiento, codificación) -> (etiqueta, aguja); manda la aguja más larga
        for label, form, enc, rx in regexes:
            for m in rx.finditer(data):
                key = (m.start(), enc)
                if key not in hits or len(form) > len(hits[key][1]):
                    hits[key] = (label, form)
        for (offset, enc), (label, form) in sorted(hits.items()):
            findings += 1
            print("HALLAZGO: %s · desplazamiento %d · %s · %s: %s" % (path, offset, enc, label, form))
    print("check-build-paths: %d archivo(s) revisados, %d hallazgo(s)" % (scanned, findings))
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
