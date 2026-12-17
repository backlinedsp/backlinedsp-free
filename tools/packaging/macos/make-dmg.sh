#!/usr/bin/env bash
# BacklineDSP: DMG universal (x86-64 + arm64) de BacklineDSP Free (WS-041, entrega a). SIN EJECUTAR todavía en macOS
# (no hay máquina): sólo revisado con `bash -n`. El procedimiento de prueba para WS-042 está en tools/packaging/README.md.
#
# Uso:  tools/packaging/macos/make-dmg.sh [opciones]       (o tools/package.sh --preset mac-clang)
#   --preset <p>   preset ya compilado (por defecto mac-clang)
#   --config <c>   configuración compilada (por defecto Release)
#   --app <ruta>   bundle .app (por defecto build/<preset>/free/backlinedsp-free_artefacts/<config>/backlinedsp-free.app)
#   --out <dir>    carpeta de salida (por defecto $BACKLINEDSP_PACKAGE_OUTPUT_DIR o <repo>/build/package)
#   --version <v>  versión (por defecto la de project(BacklineDSP VERSION ...); admite sufijo: 0.10.0-beta.24)
#   --no-remote    no incluye el remoto web aunque exista remote-ui/dist (lo pasa tools/package.sh --no-remote)
#   -h, --help
#
# Firma y notarización (opcionales; sin variables el DMG queda SIN FIRMAR y se dice):
#   WS_APPLE_TEAM        identificador de equipo (10 caracteres)
#   WS_APPLE_ID          Apple ID para notarytool
#   WS_APPLE_PASSWORD    contraseña específica de aplicación para notarytool
#   WS_APPLE_IDENTITY    (opcional) identidad de codesign; si falta se busca "Developer ID Application" del equipo
# Las tres primeras deben estar todas o ninguna. El certificado Developer ID debe estar ya en el llavero (en CI, ver
# tools/packaging/README.md). Si algo falla no queda ningún DMG en la carpeta de salida.
# Salida: 0 bien; 1 fallo; 2 uso incorrecto o requisito ausente.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
cd "$ROOT"

PRESET=mac-clang
CONFIG=Release
APP=""
OUT="${BACKLINEDSP_PACKAGE_OUTPUT_DIR:-${WORKSTAGE_PACKAGE_OUTPUT_DIR:-$ROOT/build/package}}"
VERSION=""
NO_REMOTE=0

die() { echo "make-dmg.sh: ERROR: $1" >&2; exit "${2:-1}"; }
log() { echo "[make-dmg] $*"; }

while [ $# -gt 0 ]; do
    case "$1" in
        --preset)  PRESET="${2:?falta valor para --preset}"; shift 2 ;;
        --config)  CONFIG="${2:?falta valor para --config}"; shift 2 ;;
        --app)     APP="${2:?falta valor para --app}"; shift 2 ;;
        --out)     OUT="${2:?falta valor para --out}"; shift 2 ;;
        --no-remote) NO_REMOTE=1; shift ;;
        --version) VERSION="${2:?falta valor para --version}"; shift 2 ;;
        -h|--help) sed -n '2,19p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) die "opción desconocida: $1 (usa --help)" 2 ;;
    esac
done

# --- firma: validar antes de crear nada -------------------------------------------------------------------------
SIGN=0
n=0
[ -n "${WS_APPLE_TEAM:-}" ] && n=$((n + 1))
[ -n "${WS_APPLE_ID:-}" ] && n=$((n + 1))
[ -n "${WS_APPLE_PASSWORD:-}" ] && n=$((n + 1))
if [ "$n" -eq 3 ]; then
    SIGN=1
elif [ "$n" -ne 0 ]; then
    die "faltan variables de firma: WS_APPLE_TEAM, WS_APPLE_ID y WS_APPLE_PASSWORD deben estar todas o ninguna" 2
fi
if [ "$SIGN" = 0 ]; then
    log "FIRMA: sin firmar ni notarizar (no hay WS_APPLE_TEAM/WS_APPLE_ID/WS_APPLE_PASSWORD). Sólo para pruebas locales."
fi

[ "$(uname -s)" = Darwin ] || die "make-dmg.sh sólo se ejecuta en macOS" 2

if [ -z "$VERSION" ]; then
    VERSION="$(sed -n 's/^[[:space:]]*project([[:space:]]*BacklineDSP[[:space:]]\{1,\}VERSION[[:space:]]\{1,\}\([0-9][0-9.]*\).*/\1/p' CMakeLists.txt | head -n 1)"
    # Sufijo de prelanzamiento (set(BACKLINEDSP_VERSION_SUFFIX "beta.1" ...)): 0.9.0 → 0.9.0-beta.1
    SUFFIX="$(sed -n 's/^[[:space:]]*set([[:space:]]*BACKLINEDSP_VERSION_SUFFIX[[:space:]]\{1,\}"\([^"]*\)".*/\1/p' CMakeLists.txt | head -n 1)"
    [ -n "$SUFFIX" ] && VERSION="$VERSION-$SUFFIX"
fi
# Admite sufijo de prelanzamiento (0.10.0-beta.24): empieza por dígito y sólo lleva letras, dígitos, punto y guion
# (nada que pueda colarse en el nombre del archivo o del volumen).
case "$VERSION" in
    ""|[!0-9]*|*[!0-9A-Za-z.-]*) die "no se pudo determinar la versión o no es válida ('$VERSION'); usa --version" 2 ;;
esac
NAME="BacklineDSP-Free-$VERSION-macos-universal"

# WS-230 (c, arreglo de la ejecución n.º 7): el nombre del .app y de su binario lo decide JUCE (PRODUCT_NAME «BacklineDSP Free» en
# macOS), así que NO se da por hecho: sin --app se busca el único .app de la carpeta de artefactos (primero los nombres conocidos).
if [ -z "$APP" ]; then
    ART="$ROOT/build/$PRESET/free/backlinedsp-free_artefacts/$CONFIG"
    for cand in "$ART/BacklineDSP Free.app" "$ART/backlinedsp-free.app"; do
        [ -d "$cand" ] && { APP="$cand"; break; }
    done
    if [ -z "$APP" ]; then
        found="$(find "$ART" -maxdepth 1 -name '*.app' -type d 2>/dev/null | head -n 1 || true)"
        [ -n "$found" ] && APP="$found"
    fi
    [ -n "$APP" ] || APP="$ART/BacklineDSP Free.app"
fi
log "bundle de origen: $APP"
[ -d "$APP" ] || die "no existe el bundle $APP; compila antes con tools/build.sh --preset $PRESET (contenido de $(dirname "$APP"): $(ls "$(dirname "$APP")" 2>&1 | tr '\n' ' '))" 2
SRC_PLIST="$APP/Contents/Info.plist"
log "Info.plist de origen: $SRC_PLIST"
[ -f "$SRC_PLIST" ] || die "el bundle no tiene Contents/Info.plist ($SRC_PLIST); contenido de Contents: $(ls "$APP/Contents" 2>&1 | tr '\n' ' ')" 2
EXE_NAME="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$SRC_PLIST" 2>/dev/null || true)"
if [ -z "$EXE_NAME" ]; then
    echo "make-dmg.sh: claves del Info.plist de origen ($SRC_PLIST):" >&2
    /usr/libexec/PlistBuddy -c 'Print' "$SRC_PLIST" 2>&1 | head -n 40 >&2 || true
    echo "make-dmg.sh: contenido de $APP/Contents/MacOS: $(ls "$APP/Contents/MacOS" 2>&1 | tr '\n' ' ')" >&2
    # Respaldo: si el plist no declara el ejecutable, se usa el único archivo de Contents/MacOS.
    EXE_NAME="$(ls "$APP/Contents/MacOS" 2>/dev/null | head -n 1 || true)"
    [ -n "$EXE_NAME" ] || die "$SRC_PLIST no tiene CFBundleExecutable y Contents/MacOS está vacío" 2
    log "AVISO: CFBundleExecutable ausente; se usa el binario encontrado: $EXE_NAME"
fi
EXE="$APP/Contents/MacOS/$EXE_NAME"
log "binario: $EXE"
[ -f "$EXE" ] || die "no existe el binario $EXE (CFBundleExecutable='$EXE_NAME' de $SRC_PLIST); contenido de Contents/MacOS: $(ls "$APP/Contents/MacOS" 2>&1 | tr '\n' ' ')" 2
ARCHS="$(lipo -archs "$EXE")"
log "arquitecturas: $ARCHS"
case "$ARCHS" in
    *x86_64*arm64*|*arm64*x86_64*) ;;
    *) die "el binario no es universal (arquitecturas: $ARCHS); compila con el preset mac-clang" 2 ;;
esac

IDENTITY=""
if [ "$SIGN" = 1 ]; then
    IDENTITY="${WS_APPLE_IDENTITY:-}"
    if [ -z "$IDENTITY" ]; then
        IDENTITY="$(security find-identity -v -p codesigning | sed -n "s/.*\"\\(Developer ID Application: .*(${WS_APPLE_TEAM})\\)\".*/\\1/p" | head -n 1)"
    fi
    [ -n "$IDENTITY" ] || die "no hay identidad 'Developer ID Application' del equipo $WS_APPLE_TEAM en el llavero (WS_APPLE_IDENTITY)" 2
fi

# --- trabajo en carpeta temporal (todo o nada) ------------------------------------------------------------------
mkdir -p "$OUT"
WORK="$(mktemp -d "$OUT/.work.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
BUNDLE="$WORK/stage/BacklineDSP Free.app"
mkdir -p "$WORK/stage"
cp -R "$APP" "$BUNDLE"

# Permiso de micrófono y asociación .backline (fragmento tools/packaging/macos/Info.plist), antes de firmar.
PLIST="$BUNDLE/Contents/Info.plist"
log "bundle de trabajo: $BUNDLE (Info.plist: $PLIST)"
[ -f "$PLIST" ] || die "la copia del bundle no tiene Info.plist: $PLIST"
if ! /usr/libexec/PlistBuddy -c 'Print :NSMicrophoneUsageDescription' "$PLIST" >/dev/null 2>&1; then
    text="$(/usr/libexec/PlistBuddy -c 'Print :NSMicrophoneUsageDescription' "$ROOT/tools/packaging/macos/Info.plist")"
    /usr/libexec/PlistBuddy -c "Add :NSMicrophoneUsageDescription string $text" "$PLIST"
    log "Info.plist: añadido NSMicrophoneUsageDescription"
fi
if ! /usr/libexec/PlistBuddy -c 'Print :CFBundleDocumentTypes' "$PLIST" >/dev/null 2>&1; then
    /usr/libexec/PlistBuddy -c 'Merge '"$ROOT/tools/packaging/macos/Info.plist"' :' "$PLIST" 2>/dev/null || true
fi
# WS-230 (c): el identificador de paquete es explícito (BUNDLE_ID en free/CMakeLists.txt). Si el bundle trae otro, se corrige
# antes de firmar y se anota; si no lo trae, se añade.
BUNDLE_ID_WANTED="com.backlinedsp.free"
BUNDLE_ID_NOW="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$PLIST" 2>/dev/null || true)"
if [ "$BUNDLE_ID_NOW" != "$BUNDLE_ID_WANTED" ]; then
    log "Info.plist: CFBundleIdentifier era '$BUNDLE_ID_NOW'; se fija a $BUNDLE_ID_WANTED"
    /usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier $BUNDLE_ID_WANTED" "$PLIST" 2>/dev/null         || /usr/libexec/PlistBuddy -c "Add :CFBundleIdentifier string $BUNDLE_ID_WANTED" "$PLIST"
fi
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$ROOT/LICENSE" "$ROOT/TERMS.md" "$ROOT/DISCLAIMER.md" "$WORK/stage/"
# WS-247: LEEME a la vista al abrir el .dmg, con los pasos para autorizar una app sin notarizar (Gatekeeper).
[ -s "$ROOT/tools/packaging/macos/LEEME-mac.txt" ] || die "falta tools/packaging/macos/LEEME-mac.txt"
cp "$ROOT/tools/packaging/macos/LEEME-mac.txt" "$WORK/stage/LEEME.txt"
# Remoto web (WS-037): el motor lo busca en <ejecutable>/remote-ui y, si no existe, en ../Resources/remote-ui. En un .app
# el segundo es el sitio correcto (Contents/MacOS es sólo para código firmable). Se copia ANTES de firmar para que quede
# sellado. Si el build lo dejó también en Contents/MacOS/remote-ui (BACKLINEDSP_BUILD_REMOTE_UI=ON) se retira de la copia.
rm -rf "$BUNDLE/Contents/MacOS/remote-ui"
if [ "$NO_REMOTE" = 1 ]; then
    log "remoto web: no se incluye (--no-remote)"
elif [ -f "$ROOT/remote-ui/dist/index.html" ]; then
    mkdir -p "$BUNDLE/Contents/Resources/remote-ui"
    cp -R "$ROOT/remote-ui/dist/." "$BUNDLE/Contents/Resources/remote-ui/"
    [ -f "$BUNDLE/Contents/Resources/remote-ui/index.html" ] || die "no se pudo copiar remote-ui/dist al bundle"
    log "remoto web incluido en Contents/Resources/remote-ui"
else
    log "AVISO: no existe remote-ui/dist/index.html; el DMG saldrá SIN remoto web (compila con -DBACKLINEDSP_BUILD_REMOTE_UI=ON)"
fi

# WS-251: ningún archivo del paquete puede llevar dentro rutas del equipo que lo compiló (raíz del repositorio ni carpeta
# del usuario). Python es REQUISITO del empaquetado: si no hay ninguno, el script falla (no se salta la comprobación).
# Sólo se prueban los candidatos conocidos (python3, python, py) y cada uno debe ser un Python 3 de verdad; sin ganchos ni
# variables que sustituyan el comando o inyecten archivos (las paradas se prueban en tools/tests/test-check-build-paths.sh).
find_python() {
    local cand
    for cand in python3 python py; do
        if command -v "$cand" >/dev/null 2>&1 && "$cand" -c 'import sys; sys.exit(0 if sys.version_info[0] == 3 else 1)' >/dev/null 2>&1; then
            echo "$cand"; return 0
        fi
    done
    return 1
}
check_build_paths() {  # $1 = carpeta (o .app) a revisar
    local py canary
    py="$(find_python)" || die "no hay Python 3 (python3, python o py): la comprobación de rutas del equipo (WS-251) es obligatoria y no se omite" 2
    # Canario: antes de confiar en el intérprete, tiene que DETECTAR un archivo sintético con la raíz (fuera de lo que se empaqueta).
    canary="$WORK/canary"
    mkdir -p "$canary"
    printf 'canario de WS-251: %s/x.obj
' "$ROOT" > "$canary/canario.txt"
    if "$py" "$ROOT/tools/check-build-paths.py" --root "$ROOT" "$canary" >/dev/null 2>&1; then
        rm -rf "$canary"
        die "el Python elegido ($py) no detecta el archivo canario: no se puede confiar en la comprobación de rutas (WS-251)" 2
    fi
    rm -rf "$canary"
    "$py" "$ROOT/tools/check-build-paths.py" --root "$ROOT" "$1"         || die "el paquete contiene rutas del equipo de compilación (WS-251); no se genera ningún artefacto" 9
}
check_build_paths "$WORK/stage"  # el .app y lo que viaja junto a él en el .dmg

# Firma. La edición del Info.plist de arriba ocurre SIEMPRE antes: cambiar el plist después invalida la firma.
if [ "$SIGN" = 1 ]; then
    log "codesign con '$IDENTITY'"
    codesign --force --deep --options runtime --timestamp --sign "$IDENTITY" "$BUNDLE" \
        || die "codesign falló"
    codesign --verify --deep --strict "$BUNDLE" || die "la verificación de codesign falló"
else
    # Sin identidad: firma ad hoc ("-"). Editar el Info.plist invalida la firma ad hoc que el enlazador pone en Apple
    # Silicon, y macOS mata o rechaza un bundle con firma rota. La ad hoc no sustituye a Developer ID (Gatekeeper
    # seguirá avisando) pero deja el bundle coherente.
    log "codesign ad hoc (sin identidad)"
    codesign --force --deep --sign - "$BUNDLE" || die "la firma ad hoc falló"
    if codesign --verify --deep --strict "$BUNDLE" 2>&1; then
        log "verificación de la firma ad hoc: válida"
    else
        die "la verificación de la firma ad hoc falló"
    fi
fi

# --- DMG ---------------------------------------------------------------------------------------------------------
DMG="$WORK/$NAME.dmg"
if command -v create-dmg >/dev/null 2>&1; then
    create-dmg --volname "BacklineDSP Free $VERSION" --app-drop-link 480 170 --icon "BacklineDSP Free.app" 160 170 \
        "$DMG" "$WORK/stage" || die "create-dmg falló"
else
    ln -s /Applications "$WORK/stage/Applications"
    hdiutil create -volname "BacklineDSP Free $VERSION" -srcfolder "$WORK/stage" -ov -format UDZO "$DMG" >/dev/null \
        || die "hdiutil falló"
fi
[ -s "$DMG" ] || die "el DMG salió vacío"

if [ "$SIGN" = 1 ]; then
    codesign --force --timestamp --sign "$IDENTITY" "$DMG" || die "codesign del DMG falló"
    log "notarizando (puede tardar unos minutos)"
    xcrun notarytool submit "$DMG" --apple-id "$WS_APPLE_ID" --team-id "$WS_APPLE_TEAM" \
        --password "$WS_APPLE_PASSWORD" --wait || die "la notarización falló"
    xcrun stapler staple "$DMG" || die "stapler falló"
fi

mv -f "$DMG" "$OUT/$NAME.dmg"
(cd "$OUT" && shasum -a 256 "$NAME.dmg" > "$NAME.sha256")
log "artefacto: $OUT/$NAME.dmg ($(wc -c < "$OUT/$NAME.dmg" | tr -d ' ') bytes, arquitecturas: $ARCHS)"
if [ "$SIGN" = 1 ]; then log "RESULTADO: DMG firmado y notarizado"; else log "RESULTADO: DMG SIN FIRMAR"; fi
