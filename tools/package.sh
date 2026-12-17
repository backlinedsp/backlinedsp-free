#!/usr/bin/env bash
# BacklineDSP: empaquetado de la edición Free a partir de un build Release del preset (WS-041, entrega a).
#
# Windows: genera BacklineDSP-Free-<versión>-win64.zip (portable) y, si Inno Setup está instalado,
#          BacklineDSP-Free-<versión>-win64.exe (instalador). macOS: delega en tools/packaging/macos/make-dmg.sh.
# Nunca compila por su cuenta salvo con --build (que usa tools/build.sh y su lock). Nunca instala nada.
#
# Uso:  tools/package.sh [opciones]
#   --preset <p>     preset ya compilado (por defecto: win-msvc en Windows, mac-clang en macOS)
#   --config <c>     configuración compilada (por defecto Release)
#   --out <dir>      carpeta de salida (por defecto $BACKLINEDSP_PACKAGE_OUTPUT_DIR o <repo>/build/package)
#   --version <v>    fuerza la versión (por defecto la de project(BacklineDSP VERSION ...) en CMakeLists.txt)
#   --no-installer   no intenta generar el instalador aunque Inno Setup exista
#   --release        copia el paquete a releases/windows/ (sólo al cortar una versión; no sobrescribe)
#   --release-force  con --release, sobrescribe la versión ya copiada
#   --build          compila antes los targets necesarios con tools/build.sh --no-test
#   --build-remote   reconstruye antes remote-ui/dist (npm run build; npm.cmd en Windows). Sin esta opción, el paquete
#                    se niega a salir (código 7) si remote-ui/dist falta o es más antiguo que remote-ui/src, public,
#                    index.html o package.json: evita empaquetar un remoto web viejo (WS-138)
#   --no-remote      (sólo macOS) empaqueta sin el remoto web: no exige remote-ui/dist ni lo copia al .dmg. Es lo que usa
#                    macbook-build.sh cuando no se pide --with-remote-ui (un Mac sin Node). En Windows no se admite
#   --test-installer genera el instalador de PRUEBA (AppId, nombre y grupo propios, sin asociación .backline; WS-138) en
#                    build/package-test (o --out); es el único que debe usar tools/packaging/windows/test-install-silent.sh
#   --pro            reservado: la edición Pro se empaquetará cuando exista el preset Pro compilado (WS-040)
#   -h, --help
#
# Firma de Windows (opcional; sin variables el paquete queda SIN FIRMAR y el script lo dice):
#   WS_SIGN_PFX + WS_SIGN_PASSWORD   certificado .pfx y su contraseña (secretos de CI)
#   WS_SIGN_SUBJECT                  alternativa: nombre del sujeto de un certificado del almacén del usuario
#   WS_SIGN_TIMESTAMP_URL            servidor de sello de tiempo (por defecto http://timestamp.digicert.com)
#   WS_SIGNTOOL / WS_ISCC            rutas explícitas a signtool.exe / ISCC.exe
# Si hay variables de firma y algo falla (archivo ausente, signtool ausente, firma rechazada), el script termina con
# error y NO deja ningún artefacto en la carpeta de salida: se trabaja en una carpeta temporal y se mueve al final.
# Salida: 0 bien; 1 fallo; 2 uso incorrecto o requisito ausente; 7 remote-ui/dist ausente o desactualizado;
#         9 el paquete lleva rutas del equipo de compilación (WS-251; tools/check-build-paths.py, exige Python 3);
#         8 falta (o está vacío) el texto de licencia de alguna dependencia declarada en tools/packaging/licenses/REQUIRED.txt (WS-182).
# Variables: BACKLINEDSP_REMOTE_UI_DIR (alias antiguo: WORKSTAGE_REMOTE_UI_DIR) cambia la carpeta del remoto (por defecto <repo>/remote-ui; la usa el test del guardián).
#            BACKLINEDSP_LICENSES_DIR (alias WORKSTAGE_LICENSES_DIR) cambia la carpeta de textos de licencia (por defecto <repo>/tools/packaging/licenses; la usa
#            tools/tests/test-package-licenses.sh). El paquete lleva esos textos en licenses/ (zip e instalador).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# WS-278: los archivos de trabajo del producto (selftest, lista del escáner) van a una carpeta DENTRO del repositorio, no a la temporal del sistema.
mkdir -p "$ROOT/build/tmp-selftest"
export BACKLINEDSP_SCRATCH_DIR="${BACKLINEDSP_SCRATCH_DIR:-$ROOT/build/tmp-selftest}"

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) HOST=windows; PRESET=win-msvc ;;
    Darwin*)              HOST=macos;   PRESET=mac-clang ;;
    *)                    HOST=linux;   PRESET=linux-gcc ;;
esac
CONFIG=Release
OUT="${BACKLINEDSP_PACKAGE_OUTPUT_DIR:-${WORKSTAGE_PACKAGE_OUTPUT_DIR:-$ROOT/build/package}}"
VERSION=""
WANT_INSTALLER=1
DO_BUILD=0
BUILD_REMOTE=0
NO_REMOTE=0
TEST_INSTALLER=0
OUT_GIVEN=0
EDITION=free

die()  { echo "package.sh: ERROR: $1" >&2; exit "${2:-1}"; }
log()  { echo "[package] $*"; }

while [ $# -gt 0 ]; do
    case "$1" in
        --preset)       PRESET="${2:?falta valor para --preset}"; shift 2 ;;
        --config)       CONFIG="${2:?falta valor para --config}"; shift 2 ;;
        --out)          OUT="${2:?falta valor para --out}"; OUT_GIVEN=1; shift 2 ;;
        --version)      VERSION="${2:?falta valor para --version}"; shift 2 ;;
        --no-installer) WANT_INSTALLER=0; shift ;;
        --release) RELEASE_COPY=1; shift ;;
        --release-force) RELEASE_COPY=1; RELEASE_FORCE=1; shift ;;
        --build)        DO_BUILD=1; shift ;;
        --build-remote) BUILD_REMOTE=1; shift ;;
        --no-remote)    NO_REMOTE=1; shift ;;
        --test-installer) TEST_INSTALLER=1; shift ;;
        --pro)          EDITION=pro; shift ;;
        -h|--help)      awk 'NR > 1 { if ($0 !~ /^#/) exit; sub(/^# ?/, ""); print }' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) die "opción desconocida: $1 (usa --help)" 2 ;;
    esac
done

[ "$NO_REMOTE" = 0 ] || [ "$HOST" = macos ] || die "--no-remote sólo existe en macOS: el paquete de Windows siempre lleva el remoto web" 2
[ "$NO_REMOTE" = 0 ] || [ "$BUILD_REMOTE" = 0 ] || die "--no-remote y --build-remote se contradicen" 2
[ "$EDITION" = free ] || die "--pro está reservado: se empaquetará con el preset Pro compilado (WS-040)" 2
[ "$TEST_INSTALLER" = 1 ] && [ "$OUT_GIVEN" = 0 ] && OUT="$ROOT/build/package-test"
if [ "$TEST_INSTALLER" = 1 ] && [ "${RELEASE_COPY:-0}" = 1 ]; then die "--test-installer no se combina con --release: el instalador de prueba jamás va a releases/" 2; fi

# --- guardián del remoto web (WS-138) -----------------------------------------------------------------------------
# El paquete copia remote-ui/dist tal cual. Si alguien cambió remote-ui/src y no reconstruyó, saldría un remoto viejo
# sin que nada lo avisara. Se compara con el mtime de dist/index.html (que `vite build` reescribe siempre).
REMOTE_DIR="${BACKLINEDSP_REMOTE_UI_DIR:-${WORKSTAGE_REMOTE_UI_DIR:-$ROOT/remote-ui}}"
if [ "$BUILD_REMOTE" = 1 ]; then
    NPM=npm; [ "$HOST" = windows ] && NPM=npm.cmd
    command -v "$NPM" >/dev/null 2>&1 || die "--build-remote necesita $NPM en el PATH (Node >= 22)" 2
    log "remote-ui: $NPM run build"
    (cd "$REMOTE_DIR" && "$NPM" run build) || die "falló npm run build en $REMOTE_DIR"
fi
check_remote_dist() {
    local idx="$REMOTE_DIR/dist/index.html" newer
    if [ ! -f "$idx" ]; then
        die "no existe $idx: el remoto web no está construido. Ejecuta 'npm run build' en remote-ui/ o repite con --build-remote" 7
    fi
    # Sin -type f: borrar o añadir un archivo cambia la fecha de su carpeta, y así también se detecta (QA de WS-138).
    newer="$( { find "$REMOTE_DIR/src" "$REMOTE_DIR/public" -newer "$idx" 2>/dev/null
                for f in "$REMOTE_DIR"/index.html "$REMOTE_DIR"/package.json "$REMOTE_DIR"/package-lock.json                          "$REMOTE_DIR"/vite.config.* "$REMOTE_DIR"/svelte.config.* "$REMOTE_DIR"/tsconfig*.json; do
                    [ -e "$f" ] && [ "$f" -nt "$idx" ] && echo "$f"
                done; } | head -n 5 || true)"
    if [ -n "$newer" ]; then
        echo "package.sh: fuentes más nuevas que remote-ui/dist/index.html (hasta 5):" >&2
        echo "$newer" | sed 's/^/    /' >&2
        die "remote-ui/dist es más antiguo que sus fuentes. Reconstrúyelo con 'npm run build' en remote-ui/ o repite con --build-remote" 7
    fi
}
[ "$NO_REMOTE" = 1 ] || check_remote_dist

# --- guardia de los textos de licencia (WS-182) ------------------------------------------------------------------
# Las licencias BSD/MIT/OFL/Apache exigen llevar su texto y su aviso de copyright en las distribuciones binarias. Los
# textos viven versionados en tools/packaging/licenses/ y REQUIRED.txt declara los que tienen que existir; el paquete
# (zip e instalador) los lleva en licenses/. No dependen de build/_deps ni de node_modules.
LICENSES_DIR="${BACKLINEDSP_LICENSES_DIR:-${WORKSTAGE_LICENSES_DIR:-$ROOT/tools/packaging/licenses}}"
REQUIRED_LICENSES=()
check_licenses() {
    local list="$LICENSES_DIR/REQUIRED.txt" line name missing=()
    [ -f "$list" ] || die "no existe $list: la lista declarada de textos de licencia (WS-182)" 8
    while IFS= read -r line || [ -n "$line" ]; do
        line="${line%%#*}"; line="${line%$'\r'}"
        name="$(echo "$line" | awk '{print $1}')"
        [ -n "$name" ] || continue
        case "$name" in */*|..*|.*) die "REQUIRED.txt: nombre de archivo no válido: $name" 8 ;; esac
        REQUIRED_LICENSES+=("$name")
        [ -s "$LICENSES_DIR/$name" ] || missing+=("$name")
    done < "$list"
    [ "${#REQUIRED_LICENSES[@]}" -gt 0 ] || die "$list no declara ningún texto de licencia" 8
    if [ "${#missing[@]}" -gt 0 ]; then
        echo "package.sh: faltan (o están vacíos) textos de licencia en $LICENSES_DIR:" >&2
        printf '    %s\n' "${missing[@]}" >&2
        die "faltan ${#missing[@]} texto(s) de licencia declarados en REQUIRED.txt; el paquete no puede salir sin ellos" 8
    fi
}
check_licenses

if [ "$HOST" = macos ]; then
    DMG_EXTRA=()
    [ "$NO_REMOTE" = 1 ] && DMG_EXTRA+=(--no-remote)
    exec bash "$ROOT/tools/packaging/macos/make-dmg.sh" --preset "$PRESET" --config "$CONFIG" --out "$OUT" \
        ${VERSION:+--version "$VERSION"} ${DMG_EXTRA[@]+"${DMG_EXTRA[@]}"}
fi
[ "$HOST" = windows ] || die "el empaquetado de Linux (AppImage/Flatpak) queda fuera de v1" 2

# --- versión ----------------------------------------------------------------------------------------------------
if [ -z "$VERSION" ]; then
    VERSION="$(sed -n 's/^[[:space:]]*project([[:space:]]*BacklineDSP[[:space:]]\{1,\}VERSION[[:space:]]\{1,\}\([0-9][0-9.]*\).*/\1/p' CMakeLists.txt | head -n 1)"
    # Sufijo de prelanzamiento (set(BACKLINEDSP_VERSION_SUFFIX "beta.1" ...)): 0.9.0 → 0.9.0-beta.1
    SUFFIX="$(sed -n 's/^[[:space:]]*set([[:space:]]*BACKLINEDSP_VERSION_SUFFIX[[:space:]]\{1,\}"\([^"]*\)".*/\1/p' CMakeLists.txt | head -n 1)"
    [ -n "$SUFFIX" ] && VERSION="$VERSION-$SUFFIX"
fi
[[ "$VERSION" =~ ^[0-9]+(\.[0-9]+)*(-[0-9A-Za-z.]+)?$ ]] || die "no se pudo determinar la versión (project(BacklineDSP VERSION ...)); usa --version" 2
NAME="BacklineDSP-Free-$VERSION-win64"

# --- firma: se valida TODO antes de crear nada ------------------------------------------------------------------
SIGN_MODE=none
SIGNTOOL=""
find_signtool() {
    if [ -n "${WS_SIGNTOOL:-}" ]; then
        [ -f "$WS_SIGNTOOL" ] && { echo "$WS_SIGNTOOL"; return 0; }
        return 1
    fi
    if command -v signtool >/dev/null 2>&1; then command -v signtool; return 0; fi
    local kits="/c/Program Files (x86)/Windows Kits/10/bin" found
    found="$(ls -d "$kits"/*/x64/signtool.exe 2>/dev/null | sort -V | tail -n 1 || true)"
    if [ -n "$found" ]; then echo "$found"; return 0; fi
    return 1
}
if [ -n "${WS_SIGN_PFX:-}" ]; then
    [ -n "${WS_SIGN_PASSWORD:-}" ] || die "WS_SIGN_PFX definido pero falta WS_SIGN_PASSWORD" 2
    [ -f "$WS_SIGN_PFX" ] || die "WS_SIGN_PFX apunta a un archivo que no existe: $WS_SIGN_PFX" 2
    SIGNTOOL="$(find_signtool)" || die "hay variables de firma pero no se encuentra signtool.exe (Windows SDK; o WS_SIGNTOOL)" 2
    SIGN_MODE=pfx
elif [ -n "${WS_SIGN_SUBJECT:-}" ]; then
    SIGNTOOL="$(find_signtool)" || die "hay variables de firma pero no se encuentra signtool.exe (Windows SDK; o WS_SIGNTOOL)" 2
    SIGN_MODE=subject
elif [ -n "${WS_SIGN_PASSWORD:-}" ]; then
    die "WS_SIGN_PASSWORD definido sin WS_SIGN_PFX ni WS_SIGN_SUBJECT" 2
fi
if [ "$SIGN_MODE" = none ]; then
    log "FIRMA: sin firmar (no hay WS_SIGN_PFX ni WS_SIGN_SUBJECT). Sólo válido para pruebas locales."
else
    log "FIRMA: activa ($SIGN_MODE) con $(basename "$SIGNTOOL")"
fi

sign_file() {  # $1 = archivo a firmar
    local ts="${WS_SIGN_TIMESTAMP_URL:-http://timestamp.digicert.com}" f
    [ "$SIGN_MODE" = none ] && return 0
    f="$(cygpath -w "$1")"
    if [ "$SIGN_MODE" = pfx ]; then
        "$SIGNTOOL" sign /fd SHA256 /tr "$ts" /td SHA256 /f "$(cygpath -w "$WS_SIGN_PFX")" /p "$WS_SIGN_PASSWORD" "$f" >/dev/null 2>&1 \
            || die "signtool rechazó la firma de $(basename "$1")"
    else
        "$SIGNTOOL" sign /fd SHA256 /tr "$ts" /td SHA256 /n "$WS_SIGN_SUBJECT" "$f" >/dev/null 2>&1 \
            || die "signtool rechazó la firma de $(basename "$1") con el sujeto '$WS_SIGN_SUBJECT'"
    fi
    log "firmado: $(basename "$1")"
}

# --- binarios ---------------------------------------------------------------------------------------------------
BUILD_DIR="$ROOT/build/$PRESET"
APP_EXE="$BUILD_DIR/free/backlinedsp-free_artefacts/$CONFIG/backlinedsp-free.exe"
CLI_EXE="$BUILD_DIR/core/$CONFIG/backlinedsp-cli.exe"
if [ "$DO_BUILD" = 1 ]; then
    bash "$ROOT/tools/build.sh" --preset "$PRESET" --config "$CONFIG" --no-test --target backlinedsp-free --target backlinedsp-cli \
        || die "falló la compilación previa"
fi
[ -f "$APP_EXE" ] || die "no existe $APP_EXE; compila antes con tools/build.sh --preset $PRESET (o usa --build)" 2
[ -f "$CLI_EXE" ] || die "no existe $CLI_EXE; compila antes con tools/build.sh --preset $PRESET (o usa --build)" 2

# --- Inno Setup (opcional) --------------------------------------------------------------------------------------
ISCC=""
if [ "$WANT_INSTALLER" = 1 ]; then
    if [ -n "${WS_ISCC:-}" ]; then
        [ -f "$WS_ISCC" ] || die "WS_ISCC apunta a un archivo que no existe: $WS_ISCC" 2
        ISCC="$WS_ISCC"
    elif command -v ISCC >/dev/null 2>&1; then
        ISCC="$(command -v ISCC)"
    else
        local_apps=""
        if [ -n "${LOCALAPPDATA:-}" ]; then local_apps="$(cygpath -u "$LOCALAPPDATA")/Programs/Inno Setup 6"; fi
        for d in "/c/Program Files (x86)/Inno Setup 6" "/c/Program Files/Inno Setup 6" "$local_apps"; do
            if [ -n "$d" ] && [ -f "$d/ISCC.exe" ]; then ISCC="$d/ISCC.exe"; break; fi
        done
    fi
    if [ -z "$ISCC" ]; then
        log "INSTALADOR: Inno Setup 6 no está instalado; se genera sólo el zip. Instálalo con"
        log "            winget install --id JRSoftware.InnoSetup -e   (ver tools/packaging/README.md) y repite."
    fi
fi

# --- carpeta de trabajo (todo o nada) ---------------------------------------------------------------------------
mkdir -p "$OUT"
# WS-230 (c, ejecución n.º 8): --out puede venir RELATIVO (el workflow pasa build/package). ISCC resuelve las rutas relativas respecto a
# la carpeta del .iss, no a la actual, y no encontraba SourceDir\backlinedsp-free.exe: OUT, WORK y STAGE son SIEMPRE absolutos.
OUT="$(cd "$OUT" && pwd)"
WORK="$(mktemp -d "$OUT/.work.XXXXXX")"
WORK="$(cd "$WORK" && pwd)"
trap 'rm -rf "$WORK"' EXIT
STAGE="$WORK/stage/$NAME"
mkdir -p "$STAGE"

cp "$APP_EXE" "$STAGE/backlinedsp-free.exe"
cp "$CLI_EXE" "$STAGE/backlinedsp-cli.exe"
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$ROOT/LICENSE" "$ROOT/TERMS.md" "$ROOT/DISCLAIMER.md" "$STAGE/"
cp "$ROOT/tools/packaging/windows/LEEME.txt" "$STAGE/LEEME.txt"
# WS-037: el remoto web construido (remote-ui/dist) viaja junto al ejecutable; el motor lo sirve desde remote-ui/.
mkdir -p "$STAGE/remote-ui" && cp -R "$REMOTE_DIR/dist/." "$STAGE/remote-ui/"
# WS-182: textos íntegros de las licencias de terceros (los declarados en REQUIRED.txt, que check_licenses ya comprobó).
mkdir -p "$STAGE/licenses"
for f in REQUIRED.txt "${REQUIRED_LICENSES[@]}"; do cp "$LICENSES_DIR/$f" "$STAGE/licenses/$f"; done

# Lo que jamás puede viajar en un paquete (no se copian carpetas, pero se comprueba por si alguien añade rutas).
FORBIDDEN_RE='(^|/)(pro|plugins-test|tasks|\.claude)(/|$)|docs/internal|torture|LICENSE-PRO|\.pdb$|\.lib$|\.ilk$'
verify_listing() {  # $1 = archivo con rutas relativas, una por línea
    if grep -Eiq "$FORBIDDEN_RE" "$1"; then
        echo "package.sh: ERROR: el paquete contendría rutas prohibidas:" >&2
        grep -Ei "$FORBIDDEN_RE" "$1" >&2
        exit 1
    fi
    local must
    for must in backlinedsp-free.exe backlinedsp-cli.exe THIRD_PARTY_NOTICES.md LICENSE TERMS.md DISCLAIMER.md LEEME.txt; do
        grep -qx "$must" "$1" || die "falta $must en el paquete"
    done
    for must in "${REQUIRED_LICENSES[@]}"; do
        grep -qx "licenses/$must" "$1" || die "falta licenses/$must en el paquete (WS-182)" 8
    done
}
list_stage() { (cd "$STAGE" && find . -type f | sed 's|^\./||' | LC_ALL=C sort) > "$WORK/listing.txt"; }
list_stage
verify_listing "$WORK/listing.txt"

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
check_build_paths "$STAGE"

sign_file "$STAGE/backlinedsp-free.exe"
sign_file "$STAGE/backlinedsp-cli.exe"

# --- instalador (antes de añadir portable.txt: el instalador no lo lleva) ---------------------------------------
INSTALLER=""
if [ -n "$ISCC" ]; then
    log "INSTALADOR: compilando con $(basename "$(dirname "$ISCC")")"
    ISCC_EXTRA=(); [ "$TEST_INSTALLER" = 1 ] && ISCC_EXTRA=("/DTestInstaller=1")
    log "INSTALADOR: ISCC=$ISCC"
    log "INSTALADOR: SourceDir=$(cygpath -w "$STAGE")  OutputDir=$(cygpath -w "$WORK")  script=$(cygpath -w "$ROOT/tools/packaging/windows/backlinedsp-free.iss")"
    log "INSTALADOR: contenido de STAGE:"; ls -la "$STAGE" | sed 's/^/[package]   /'
    [ -f "$STAGE/backlinedsp-free.exe" ] || die "antes de llamar a ISCC no existe $STAGE/backlinedsp-free.exe (SourceDir de Windows: $(cygpath -w "$STAGE"))"
    case "$(cygpath -w "$STAGE")" in [A-Za-z]:\\*) ;; *) die "SourceDir no es una ruta absoluta de Windows: $(cygpath -w "$STAGE")" ;; esac
    MSYS2_ARG_CONV_EXCL="*" "$ISCC" /Qp "${ISCC_EXTRA[@]}" "/DAppVersion=$VERSION" "/DSourceDir=$(cygpath -w "$STAGE")" "/DOutputDir=$(cygpath -w "$WORK")" \
        "/DOutputBaseName=$NAME" "$(cygpath -w "$ROOT/tools/packaging/windows/backlinedsp-free.iss")" \
        || die "ISCC falló al compilar el instalador"
    INSTALLER="$WORK/$NAME.exe"
    [ -f "$INSTALLER" ] || die "ISCC terminó bien pero no produjo $NAME.exe"
    sign_file "$INSTALLER"
fi

# --- zip portable ------------------------------------------------------------------------------------------------
cp "$ROOT/tools/packaging/windows/portable.txt" "$STAGE/portable.txt"
check_build_paths "$STAGE"  # WS-251: todo lo que entra en el zip queda revisado (portable.txt se copia tras la primera pasada)
list_stage
verify_listing "$WORK/listing.txt"
ZIP="$WORK/$NAME.zip"
if [ -x /c/Windows/System32/tar.exe ]; then
    /c/Windows/System32/tar.exe -a -c -f "$(cygpath -w "$ZIP")" -C "$(cygpath -w "$WORK/stage")" "$NAME" \
        || die "tar.exe no pudo crear el zip"
elif command -v zip >/dev/null 2>&1; then
    (cd "$WORK/stage" && zip -q -r "$ZIP" "$NAME") || die "zip falló"
else
    die "no hay herramienta para crear el zip (tar.exe de Windows o zip)" 2
fi
[ -s "$ZIP" ] || die "el zip salió vacío"

if [ "$TEST_INSTALLER" = 1 ] && [ -f "$OUT/$NAME.exe" ] && [ ! -f "$OUT/$NAME.test-installer" ]; then
    die "--test-installer: en $OUT ya hay un $NAME.exe que no es de prueba; no se sobrescribe. Usa otra carpeta con --out" 2
fi
# --- publicar (mover al destino sólo ahora) ---------------------------------------------------------------------
mv -f "$ZIP" "$OUT/$NAME.zip"
ARTIFACTS=("$NAME.zip")
if [ -n "$INSTALLER" ]; then
    mv -f "$INSTALLER" "$OUT/$NAME.exe"
    ARTIFACTS+=("$NAME.exe")
fi
(cd "$OUT" && sha256sum "${ARTIFACTS[@]}" > "$NAME.sha256")
# Marca del instalador de PRUEBA (WS-138): el instalador real y el de prueba se llaman igual, así que
# test-install-silent.sh no se fía de la carpeta: exige esta marca con el SHA-256 del .exe que va a ejecutar.
rm -f "$OUT/$NAME.test-installer"
if [ "$TEST_INSTALLER" = 1 ] && [ -n "$INSTALLER" ]; then
    (cd "$OUT" && sha256sum "$NAME.exe" > "$NAME.test-installer")
fi

log "contenido del paquete ($NAME):"
sed 's/^/[package]   /' "$WORK/listing.txt"
log "artefactos en $OUT:"
for f in "${ARTIFACTS[@]}" "$NAME.sha256"; do
    log "  $f ($(wc -c < "$OUT/$f" | tr -d ' ') bytes)"
done
# Copia local ordenada para el dueño (releases/ está fuera de git): sólo con --release, para que un paquete de prueba
# no pise una versión cortada (incidente 2026-10-30: un build intermedio sustituyó la beta.2).
if [ "${RELEASE_COPY:-0}" = 1 ]; then
    RELEASES="$ROOT/releases/windows"
    if ls "$RELEASES"/BacklineDSP-Free-"$VERSION"-win64.exe >/dev/null 2>&1 && [ "${RELEASE_FORCE:-0}" != 1 ]; then
        log "AVISO: releases/windows ya tiene la versión $VERSION; no se sobrescribe (usa --release-force)"
    else
        mkdir -p "$RELEASES" && cp -f "$OUT"/BacklineDSP-Free-"$VERSION"-win64.* "$RELEASES"/ 2>/dev/null && log "copia en $RELEASES"
    fi
fi
if [ "$SIGN_MODE" = none ]; then log "RESULTADO: paquete SIN FIRMAR"; else log "RESULTADO: paquete firmado ($SIGN_MODE)"; fi
if [ -z "$INSTALLER" ]; then log "RESULTADO: sin instalador (Inno Setup no disponible o --no-installer)"; fi
