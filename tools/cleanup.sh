#!/usr/bin/env bash
# BacklineDSP: cierra procesos propios huérfanos (motor, app, tests, capturas, vite de remote-ui, builds sin lock) e
# imprime la RAM libre antes y después. Incidente 2026-10-29: el portátil se colgó con varios agentes compilando a la
# vez y procesos sin cerrar. Se ejecuta al terminar cada tarea (antes de reportar), antes de cada ronda y al cerrar sesión.
#
# Uso: tools/cleanup.sh [--dry-run] [--all] [--max-age-min N] [--grace-min N] [--name-pattern P1,P2]
# Con varios agentes a la vez (hallazgo WS-056) sólo cierra procesos sin padre vivo o con más de N minutos (30 por
# defecto): los que tienen padre vivo y son recientes son tests de otro agente y se listan como "en uso". --all cierra
# todos (sólo si sabes que nadie más trabaja). Nunca toca procesos de otras aplicaciones del usuario. Salida 0, salvo 2 si en macOS/Linux se pasa --name-pattern o --grace-min (no implementados allí).
# WS-330 (Windows): "sin padre vivo" exige además >= --grace-min minutos (5 por defecto), porque el padre intermedio de un
# test lanzado por el script de otro agente puede haber salido. --name-pattern (patrones -like) vigila sólo esos nombres
# y desactiva el resto de reglas (para pruebas con procesos sustitutos).
set -u
repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dry=0; all=0; max_age_min=30; grace_min=5; grace_set=0; name_pattern=""
while [ $# -gt 0 ]; do
    case "$1" in
        --dry-run) dry=1; shift ;;
        --all) all=1; shift ;;
        --max-age-min) max_age_min="${2:?falta valor}"; shift 2 ;;
        --grace-min) grace_min="${2:?falta valor}"; grace_set=1; shift 2 ;;
        --name-pattern) name_pattern="${2:?falta valor}"; shift 2 ;;
        *) echo "opción desconocida: $1"; exit 0 ;;
    esac
done

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        args=(-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "$(cygpath -w "$repo_root/tools/cleanup.ps1")" -MaxAgeMin "$max_age_min" -GraceMin "$grace_min")
        [ -n "$name_pattern" ] && args+=(-NamePattern "$name_pattern")
        [ $dry = 1 ] && args+=(-DryRun)
        [ $all = 1 ] && args+=(-All)
        exec powershell.exe "${args[@]}"
        ;;
esac

# macOS / Linux: --name-pattern y --grace-min sólo existen en Windows; ignorarlos en silencio podría cerrar de más
# (p. ej. `--name-pattern X --all` cerraría todos los backlinedsp-*), así que se rechazan (WS-330).
if [ -n "$name_pattern" ] || [ $grace_set = 1 ]; then
    echo "ERROR: --name-pattern y --grace-min sólo están implementados en Windows; no se ejecuta nada." >&2
    exit 2
fi
free_mb() {
    if [ "$(uname -s)" = Darwin ]; then
        vm_stat 2>/dev/null | awk '/page size of/ {ps=$8} /Pages (free|inactive)/ {gsub(/\./,"",$NF); n+=$NF} END {printf "%d", n*ps/1048576}'
    else
        awk '/MemAvailable/ {printf "%d", $2/1024}' /proc/meminfo 2>/dev/null
    fi
}
echo "RAM antes: $(free_mb) MB libres"

# Sólo binarios nuestros (nombre de proceso backlinedsp-*; también workstage-* durante la transición, WS-230 c), no
# cualquier ruta que contenga ese texto.
patterns=('(^|/)(workstage|backlinedsp)-[A-Za-z0-9-]+( |$)' "node .*$repo_root/remote-ui")
if [ ! -d "$repo_root/build/.lock" ]; then
    patterns+=("cmake --build.*$repo_root" "ctest .*$repo_root" "clang.*$repo_root" "ld .*$repo_root")
else
    echo "build/.lock presente: no se tocan procesos de compilación."
fi

found=0
for pat in "${patterns[@]}"; do
    pids="$(pgrep -f -- "$pat" 2>/dev/null | grep -v "^$$\$" || true)"
    [ -z "$pids" ] && continue
    found=1
    for pid in $pids; do
        line="$(ps -o pid=,rss=,comm= -p "$pid" 2>/dev/null | awk '{printf "%s  %d MB  %s", $1, $2/1024, $3}')"
        if [ $all = 0 ]; then
            ppid="$(ps -o ppid= -p "$pid" 2>/dev/null | tr -d ' ')"
            # macOS no tiene etimes: se parsea etime ([[dd-]hh:]mm:ss).
            age_s="$(ps -o etime= -p "$pid" 2>/dev/null | tr -d ' ' | awk -F'[-:]' '{ n=NF; s=$n; m=(n>=2)?$(n-1):0; h=(n>=3)?$(n-2):0; d=(n>=4)?$(n-3):0; printf "%d", ((d*24+h)*60+m)*60+s }')"
            if [ -n "$ppid" ] && [ "$ppid" != 1 ] && kill -0 "$ppid" 2>/dev/null && [ "${age_s:-0}" -lt $((max_age_min * 60)) ]; then
                echo "$line  ($pat)  en uso por otro agente (padre $ppid vivo, ${age_s}s): no se toca"
                continue
            fi
        fi
        echo "$line  ($pat)"
        [ $dry = 0 ] && kill -9 "$pid" 2>/dev/null && echo "  cerrado $pid"
    done
done
[ $found = 0 ] && echo "Sin procesos propios huérfanos."

sleep 1
free_after="$(free_mb)"
echo "RAM después: ${free_after} MB libres"
[ "${free_after:-0}" -lt 6144 ] && echo "AVISO: menos de 6 GB libres. No lanzar builds ni subagentes nuevos hasta liberar memoria."
exit 0
