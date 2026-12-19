#!/usr/bin/env bash
# BacklineDSP: configure + build + ctest serializados con un lock (WS-023).
#
# Varios agentes o terminales compilando a la vez en el mismo directorio de build provocan LNK1181, .obj corruptos y
# ejecutables borrados durante el descubrimiento de tests. Este script toma `build/.lock` (un directorio: mkdir es
# atómico en Git Bash, macOS y Linux, sin depender de flock) y sólo entonces ejecuta los pasos. Las demás invocaciones
# esperan su turno y lo dejan anotado en el log con marcas de tiempo.
#
# Uso:  tools/build.sh [opciones]
#   --preset <p>     preset de CMake (por defecto: win-msvc en Windows, mac-clang en macOS, linux-gcc en Linux)
#   --config <c>     configuración (por defecto Release; se ignora en Ninja salvo que el preset la use)
#   --target <t>     target a compilar (repetible; por defecto todos)
#   --no-test        no ejecuta ctest
#   --test-only      sólo ctest (sin configure ni build)
#   --timeout <s>    segundos máximos esperando el lock (por defecto 1800)
#   --lock-hold <s>  mantiene el lock s segundos tras terminar (sólo para pruebas del propio lock)
#   --jobs <n>       trabajos en paralelo de cmake --build (por defecto 6 o BACKLINEDSP_BUILD_JOBS; incidente 2026-10-29)
#   --min-free-mb <n> RAM libre mínima para empezar (por defecto 6144 o BACKLINEDSP_MIN_FREE_MB; 0 desactiva la guardia)
#   --strict-tree    si un archivo fuente cambia durante el build, falla (código 6) sin repetirlo (integración y cortes)
#   --snapshot-only  sólo mide e imprime el coste de la instantánea del árbol fuente (WS-129) y sale
#   --timing         mide el build (WS-138): tiempo por archivo (cl -Bt+ vía la variable CL) y resumen de MSBuild por
#                    proyecto y tarea (-clp:PerformanceSummary). Sólo informa; no cambia lo que se compila. Pensado para
#                    redirigir la salida a un log y procesarlo con tools/build-timing-report.py
#   --test-jobs <n>  ctest en paralelo (WS-138): los tests con la etiqueta `parallel` (lógica y widgets de la UI sin ventana,
#                    sin puertos ni motor real) corren con -j n en una primera pasada y el resto, en serie, en una segunda.
#                    Por defecto 6 o BACKLINEDSP_TEST_JOBS; 1 = una sola pasada en serie como antes. El recuento total
#                    (ejecutados + omitidos) debe ser el mismo en ambos modos
#   --clean          build limpio (cmake --build --clean-first): recompila todos los objetivos, para medir el ciclo completo
#   -h, --help
# Variables: BACKLINEDSP_BUILD_LOCK_DIR (y las de arriba) cambia la ubicación del lock (por defecto <repo>/build/.lock). Los nombres antiguos WORKSTAGE_* siguen valiendo como alias.
# Salida: 0 todo bien; 1 fallo de configure/build/tests; 2 uso incorrecto; 3 tiempo de espera del lock agotado;
#         4 RAM libre insuficiente durante timeout_s (ejecutar tools/cleanup.sh y reintentar);
#         5 ejecutables de build/ en uso por otro proceso durante timeout_s (WS-094; tools/cleanup.sh);
#         6 árbol fuente modificado durante el build (WS-129): con --strict-tree al primer cambio; sin él, si vuelve a
#           cambiar durante la segunda pasada. Un cambio aislado se repite solo (touch + build incremental).
#         7 con --strict-tree: alguna prueba se omitió por la guarda de ventanas (había una app ajena en primer plano o el
#           usuario no estaba inactivo; el SKIP lleva el marcador literal «[guarda-ventanas]», que emite WindowTestGate.h;
#           WS_GUI_TESTS=0 y «sin ventanas fuera de Windows» no lo llevan; WS-367 b). El resto del resultado es el de siempre
#           (si ya había un fallo, se conserva el 1). Sin --strict-tree sólo avisa. Las omisiones por interruptor de entorno
#           (WS_PLUGIN_TESTS, WS_AUDIO_DEVICE_TESTS, WS_GUI_TESTS=0...) no cuentan.
# Omitidas (WS-367 b): al terminar cada pasada de ctest se lee build/<preset>/Testing/Temporary/LastTest.log (con
# --output-on-failure la consola NO muestra el motivo de una prueba omitida, el log sí) y el script imprime cuántas se
# omitieron en total y cuántas por la guarda de ventanas.
# Árbol compartido (WS-129): se toma una instantánea (ruta|mtime|tamaño) de las carpetas de código (core/ free/ y la de la edición de pago si existe), remote-ui/src y los
# CMake raíz al empezar y al terminar el build; los archivos que cambian en medio se listan, se les hace touch y se repite
# el build incremental una vez, para que no queden .obj compilados con una cabecera vieja.
set -u

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_root" || exit 2

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        preset="win-msvc"
        export PATH="$PATH:/c/Program Files/CMake/bin:/c/Program Files/LLVM/bin"
        ;;
    Darwin*) preset="mac-clang" ;;
    *)       preset="linux-gcc" ;;
esac
config="Release"
targets=()
run_tests=1
run_build=1
strict_tree=0
snapshot_only=0
timing=0
test_jobs="${BACKLINEDSP_TEST_JOBS:-${WORKSTAGE_TEST_JOBS:-6}}"
clean_first=0
timeout_s=1800
hold_s=0
# Incidente 2026-10-29: el portátil (32 GB) se colgó con varios agentes compilando a la vez. Tope de trabajos en
# paralelo y espera a tener RAM libre antes de empezar (ambos configurables por opción o variable de entorno).
jobs="${BACKLINEDSP_BUILD_JOBS:-${WORKSTAGE_BUILD_JOBS:-6}}"
min_free_mb="${BACKLINEDSP_MIN_FREE_MB:-${WORKSTAGE_MIN_FREE_MB:-6144}}"

while [ $# -gt 0 ]; do
    case "$1" in
        --preset)    preset="${2:?falta valor para --preset}"; shift 2 ;;
        --config)    config="${2:?falta valor para --config}"; shift 2 ;;
        --target)    targets+=("${2:?falta valor para --target}"); shift 2 ;;
        --no-test)   run_tests=0; shift ;;
        --test-only) run_build=0; shift ;;
        --timeout)   timeout_s="${2:?falta valor para --timeout}"; shift 2 ;;
        --lock-hold) hold_s="${2:?falta valor para --lock-hold}"; shift 2 ;;
        --jobs)      jobs="${2:?falta valor para --jobs}"; shift 2 ;;
        --min-free-mb) min_free_mb="${2:?falta valor para --min-free-mb}"; shift 2 ;;
        --strict-tree) strict_tree=1; shift ;;
        --snapshot-only) snapshot_only=1; shift ;;
        --timing)    timing=1; shift ;;
        --test-jobs) test_jobs="${2:?falta valor para --test-jobs}"; shift 2 ;;
        --clean)     clean_first=1; shift ;;
        -h|--help)   sed -n '2,46p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "build.sh: opción desconocida: $1 (usa --help)" >&2; exit 2 ;;
    esac
done
case "$test_jobs" in
    ''|*[!0-9]*|0) echo "build.sh: --test-jobs necesita un entero mayor o igual que 1 (recibido: '$test_jobs')" >&2; exit 2 ;;
esac


# --- Instantánea del árbol fuente (WS-129) -------------------------------------------------------------------------
tree_paths=(core free pro remote-ui/src cmake CMakeLists.txt CMakePresets.json CMakeUserPresets.json)
if stat -c '%.9Y' "$repo_root" >/dev/null 2>&1; then stat_fmt=(-c '%n|%.9Y|%s')
elif stat -c '%Y' "$repo_root" >/dev/null 2>&1; then stat_fmt=(-c '%n|%Y|%s')
else stat_fmt=(-f '%N|%m|%z'); fi

# snap_take <archivo>: ruta|mtime|tamaño de los archivos versionados y de los no versionados no ignorados, ordenado.
snap_take() {
    git ls-files -z --cached --others --exclude-standard -- "${tree_paths[@]}" 2>/dev/null | sort -zu         | xargs -0 stat "${stat_fmt[@]}" 2>/dev/null | LC_ALL=C sort > "$1"
}
# snap_diff <antes> <después>: rutas (una por línea) que difieren, aparecen o desaparecen.
snap_diff() { LC_ALL=C comm -3 "$1" "$2" | sed 's/^[[:space:]]*//' | cut -d'|' -f1 | LC_ALL=C sort -u; }
now_ms() { if [ -n "${EPOCHREALTIME:-}" ]; then local t="${EPOCHREALTIME/[.,]/}"; echo $((t / 1000)); else echo $((SECONDS * 1000)); fi; }
fmt_epoch() { date -d "@${1%.*}" +"%H:%M:%S" 2>/dev/null || date -r "${1%.*}" +"%H:%M:%S" 2>/dev/null || echo "$1"; }

if [ "$snapshot_only" = 1 ]; then
    t0="$(now_ms)"; mkdir -p "$repo_root/build"; snap_take "$repo_root/build/ws-snap.$$"; t1="$(now_ms)"
    echo "instantánea: $(wc -l < "$repo_root/build/ws-snap.$$" | tr -d ' ') archivos en $((t1 - t0)) ms"
    rm -f "$repo_root/build/ws-snap.$$"
    exit 0
fi

lock_dir="${BACKLINEDSP_BUILD_LOCK_DIR:-${WORKSTAGE_BUILD_LOCK_DIR:-$repo_root/build/.lock}}"
tag="build.sh[$$]"

ts() { date +"%Y-%m-%d %H:%M:%S.%3N" 2>/dev/null | sed 's/\.3N$//'; }
log() { echo "[$(ts)] $tag $*"; }

lock_pid() { cat "$lock_dir/pid" 2>/dev/null; }

pid_alive() { [ -n "${1:-}" ] && kill -0 "$1" 2>/dev/null; }

have_lock=0
snap_dir=""
release_lock() {
    [ -n "$snap_dir" ] && rm -rf "$snap_dir"
    if [ "$have_lock" = 1 ]; then
        rm -rf "$lock_dir"
        have_lock=0
        log "lock liberado"
    fi
}
trap release_lock EXIT
trap 'log "interrumpido"; exit 130' INT TERM

mkdir -p "$(dirname "$lock_dir")"
waited=0
announced=0
while ! mkdir "$lock_dir" 2>/dev/null; do
    holder="$(lock_pid)"
    # Lock huérfano: el dueño murió sin liberarlo (o el directorio quedó sin pid tras un corte).
    if [ -n "$holder" ] && ! pid_alive "$holder"; then
        log "lock huérfano del pid $holder: se retira"
        rm -rf "$lock_dir"
        continue
    fi
    if [ "$announced" = 0 ]; then
        log "esperando el lock (lo tiene pid=${holder:-?} desde '$(cat "$lock_dir/since" 2>/dev/null)': $(cat "$lock_dir/cmd" 2>/dev/null))"
        announced=1
    fi
    if [ "$waited" -ge "$timeout_s" ]; then
        log "ERROR: tiempo de espera agotado (${timeout_s} s)"
        exit 3
    fi
    sleep 1
    waited=$((waited + 1))
    [ $((waited % 30)) -eq 0 ] && log "sigo esperando el lock (${waited} s)"
done
have_lock=1
echo "$$" > "$lock_dir/pid"
echo "$(ts)" > "$lock_dir/since"
echo "preset=$preset config=$config targets=${targets[*]:-all} test=$run_tests" > "$lock_dir/cmd"
log "lock adquirido tras esperar ${waited} s (preset=$preset, config=$config)"

# RAM libre en MB (0 si no se puede medir). Windows vía PowerShell; macOS vía vm_stat; Linux vía /proc/meminfo.
free_mb() {
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*)
            powershell.exe -NoProfile -NonInteractive -Command \
                '[int]((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory/1024)' 2>/dev/null | tr -d '\r' ;;
        Darwin*)
            vm_stat 2>/dev/null | awk '/page size of/ {ps=$8} /Pages (free|inactive)/ {gsub(/\./,"",$NF); n+=$NF} END {printf "%d", n*ps/1048576}' ;;
        *)
            awk '/MemAvailable/ {printf "%d", $2/1024}' /proc/meminfo 2>/dev/null ;;
    esac
}

# Guardia de RAM: no empezar hasta tener al menos min_free_mb libres (otro build, el motor o la app pueden estar
# soltando memoria). Si no se alcanza en timeout_s, salir con 4 para que el agente lo anote en lugar de colgar el equipo.
free_now="$(free_mb)"; free_now="${free_now:-0}"
if [ "$min_free_mb" -gt 0 ] && [ "$free_now" -gt 0 ]; then
    ram_waited=0
    while [ "$free_now" -lt "$min_free_mb" ]; do
        if [ $ram_waited -ge "$timeout_s" ]; then
            log "ERROR: RAM libre insuficiente (${free_now} MB < ${min_free_mb} MB) tras ${ram_waited} s; ejecuta tools/cleanup.sh"
            exit 4
        fi
        [ $((ram_waited % 30)) -eq 0 ] && log "esperando RAM libre: ${free_now} MB < ${min_free_mb} MB (${ram_waited} s)"
        sleep 5; ram_waited=$((ram_waited + 5))
        free_now="$(free_mb)"; free_now="${free_now:-0}"
    done
fi
log "RAM libre al empezar: ${free_now} MB (mínimo ${min_free_mb} MB); trabajos en paralelo: ${jobs}"

run_step() {
    local name="$1"; shift
    log ">>> $name: $*"
    local start=$SECONDS
    "$@"
    local rc=$?
    log "<<< $name: exit=$rc ($((SECONDS - start)) s)"
    return $rc
}

# Guardia de ejecutables en uso (WS-094): si un proceso ajeno tiene abierto un .exe del directorio de build (un test que
# otro agente dejó corriendo, el motor de un e2e, la app lanzada desde build/), el enlazador falla con LNK1104 y el paso se
# pierde entero. Antes de compilar se espera, sin matar nada, a que no quede ningún proceso cuyo ejecutable viva en build/;
# se anota en el log quién era. Sólo en Windows (en macOS y Linux el enlazador reemplaza el archivo abierto sin error).
busy_build_exes() {
    case "$(uname -s)" in
        MINGW*|MSYS*|CYGWIN*)
            local build_win
            build_win="$(cygpath -w "$repo_root/build" 2>/dev/null || echo "$repo_root/build")"
            powershell.exe -NoProfile -NonInteractive -Command \
                "\$p = '$build_win'; Get-Process | Where-Object { \$_.Path -and \$_.Path.StartsWith(\$p, [System.StringComparison]::OrdinalIgnoreCase) } | ForEach-Object { \"\$(\$_.Id) \$(\$_.ProcessName)\" }" 2>/dev/null | tr -d '\r' ;;
        *) : ;;
    esac
}
if [ "$run_build" = 1 ]; then
    exe_waited=0
    busy="$(busy_build_exes)"
    while [ -n "$busy" ]; do
        if [ $exe_waited -ge "$timeout_s" ]; then
            log "ERROR: siguen en uso ejecutables de build/ tras ${exe_waited} s: $(echo "$busy" | tr '\n' ';'); ejecuta tools/cleanup.sh"
            exit 5
        fi
        [ $((exe_waited % 30)) -eq 0 ] && log "esperando a que terminen ejecutables de build/ (${exe_waited} s): $(echo "$busy" | tr '\n' ';')"
        sleep 5; exe_waited=$((exe_waited + 5))
        busy="$(busy_build_exes)"
    done
    [ $exe_waited -gt 0 ] && log "ejecutables de build/ libres tras ${exe_waited} s"
fi

# Una pasada de configure + build (con los targets pedidos).
do_build() {
    run_step configure cmake --preset "$preset" || return 1
    local build_cmd=(cmake --build --preset "$preset" --config "$config" --parallel "$jobs")
    for t in "${targets[@]+"${targets[@]}"}"; do build_cmd+=(--target "$t"); done
    # --clean sólo en la primera pasada: la repetición por cambios en el árbol (abajo) es incremental.
    if [ "$clean_first" = 1 ]; then build_cmd+=(--clean-first); clean_first=0; fi
    if [ "$timing" = 1 ]; then
        case "$(uname -s)" in
            MINGW*|MSYS*|CYGWIN*)
                build_cmd+=(-- "-clp:PerformanceSummary;Verbosity=minimal")
                CL="-Bt+" run_step build "${build_cmd[@]}" || return 1
                return 0 ;;
        esac
    fi
    run_step build "${build_cmd[@]}" || return 1
}
red() { if [ -t 1 ]; then printf '\033[31m%s\033[0m\n' "$*"; else echo "$*"; fi; }
# list_changed <antes> <después>: lista los archivos cambiados con su mtime nuevo (o «eliminado»).
list_changed() {
    local f m
    while IFS= read -r f; do
        m="$(awk -F'|' -v f="$f" '$1 == f {print $2; exit}' "$2" 2>/dev/null)"
        if [ -n "$m" ]; then log "  cambiado durante el build: $f (mtime $(fmt_epoch "$m"))"
        else log "  cambiado durante el build: $f (eliminado)"; fi
    done
}

rc=0
if [ "$run_build" = 1 ]; then
    mkdir -p "$repo_root/build"; snap_dir="$(mktemp -d "$repo_root/build/tmp-snap.XXXXXX")"  # WS-230: dentro del repositorio
    t0="$(now_ms)"; snap_take "$snap_dir/a"; t1="$(now_ms)"
    log "instantánea del árbol fuente: $(wc -l < "$snap_dir/a" | tr -d ' ') archivos en $((t1 - t0)) ms"
    do_build || rc=1
    if [ $rc = 0 ]; then
        snap_take "$snap_dir/b"
        changed="$(snap_diff "$snap_dir/a" "$snap_dir/b")"
        if [ -z "$changed" ]; then
            log "Árbol estable durante el build"
        else
            n="$(echo "$changed" | wc -l | tr -d ' ')"
            log "Archivos modificados durante el build: $n"
            echo "$changed" | list_changed "$snap_dir/a" "$snap_dir/b"
            if [ "$strict_tree" = 1 ]; then
                red "ERROR: árbol modificado durante el build y --strict-tree activo: sin repetir (exit 6)"
                rc=6
            else
                while IFS= read -r f; do [ -e "$f" ] && touch "$f"; done <<< "$changed"
                log "touch de $n archivo(s); repitiendo el build incremental (segunda pasada)"
                snap_take "$snap_dir/a"
                do_build || rc=1
                if [ $rc = 0 ]; then
                    snap_take "$snap_dir/b"
                    changed2="$(snap_diff "$snap_dir/a" "$snap_dir/b")"
                    if [ -n "$changed2" ]; then
                        red "ERROR: el árbol volvió a cambiar durante la segunda pasada (exit 6); el binario puede mezclar versiones"
                        echo "$changed2" | list_changed "$snap_dir/a" "$snap_dir/b"
                        rc=6
                    else
                        log "Archivos modificados durante el build: $n (repetido)"
                    fi
                fi
            fi
        fi
    fi
fi
# Omitidas (WS-367 b). Tras cada pasada de ctest se lee LastTest.log: un test omitido tiene «test cases: ... N skipped» (resumen
# de Catch2) y, si lo saltó la guarda de ventanas, el marcador literal «[guarda-ventanas]». Se acumula en skipped_total y
# skipped_window. LastTest.log lo reescribe cada ejecución de ctest; se borra antes de cada pasada para no leer uno viejo.
skipped_total=0
skipped_window=0
skip_log_missing=0
ctest_log_path() { echo "$repo_root/build/$preset/Testing/Temporary/LastTest.log"; }
ctest_pass() {  # ctest_pass <nombre> <argumentos de ctest...>
    local name="$1" lastlog pass_rc=0 counts t w
    shift
    lastlog="$(ctest_log_path)"
    rm -f "$lastlog"
    run_step "$name" ctest "$@" || pass_rc=1
    if [ -f "$lastlog" ]; then
        counts="$(LC_ALL=C awk '
            /^"/ && / start time: / { inb = 1; sk = 0; win = 0; next }
            inb && /^test cases: .*[0-9]+ skipped/ { sk = 1 }
            inb && index($0, "[guarda-ventanas]") { win = 1 }
            inb && / time elapsed: / { t += sk; if (sk && win) w += 1; inb = 0 }
            END { printf "%d %d", t, w }' "$lastlog")"
        t="${counts% *}"; w="${counts#* }"
        skipped_total=$((skipped_total + t)); skipped_window=$((skipped_window + w))
        log "$name: omitidas $t (por la guarda de ventanas: $w)"
    else
        skip_log_missing=1
        log "AVISO: $name: no se encontró $lastlog; no se pueden contar las pruebas omitidas"
    fi
    return $pass_rc
}

if [ $rc = 0 ] && [ "$run_tests" = 1 ]; then
    if [ "$test_jobs" -gt 1 ]; then
        # Dos pasadas (WS-138): primero lo etiquetado `parallel` con -j, después el resto en serie (ventanas reales, [real],
        # e2e con motor y todo lo que abre puertos: no se mezclan con carga ajena; WS-106).
        ctest_pass ctest-parallel --preset "$preset" -C "$config" --output-on-failure -L parallel -j "$test_jobs" || rc=1
        ctest_pass ctest-serial --preset "$preset" -C "$config" --output-on-failure -LE parallel || rc=1
    else
        ctest_pass ctest --preset "$preset" -C "$config" --output-on-failure || rc=1
    fi
    # Resumen de omitidas (WS-367 b): «2481/2481» oculta lo que no se ejecutó.
    log "pruebas omitidas: $skipped_total en total; $((skipped_total - skipped_window)) por interruptor de entorno u otro motivo; $skipped_window por la guarda de ventanas"
    if [ "$skipped_window" -gt 0 ]; then
        if [ "$strict_tree" = 1 ]; then
            red "ERROR: $skipped_window prueba(s) omitida(s) por la guarda de ventanas ([guarda-ventanas]) con --strict-tree (exit 7): la suite NO está completa; revisa qué ventana había en primer plano y repite"
            [ $rc = 0 ] && rc=7
        else
            log "AVISO: $skipped_window prueba(s) omitida(s) por la guarda de ventanas: no cuentan como ejecutadas (con --strict-tree sería exit 7)"
        fi
    fi
    [ "$skip_log_missing" = 1 ] && [ "$strict_tree" = 1 ] && log "AVISO: no se pudo leer LastTest.log en alguna pasada: el recuento de omitidas puede estar incompleto"
fi

if [ "$hold_s" -gt 0 ]; then
    log "conservando el lock ${hold_s} s (prueba del lock)"
    sleep "$hold_s"
fi
log "fin: exit=$rc (RAM libre al terminar: $(free_mb) MB)"
exit $rc
