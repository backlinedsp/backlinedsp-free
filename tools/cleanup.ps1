# BacklineDSP: limpieza de procesos propios huérfanos y comprobación de RAM (incidente 2026-10-29: el portátil se colgó
# con varios agentes compilando a la vez y procesos del motor/app/tests sin cerrar).
#
# Sólo toca procesos nuestros:
#   - backlinedsp-* y, durante la transición (WS-230 c), workstage-* (motor CLI, app Free/Pro, tests, capturas, workers de escaneo, stress de enumeración)
#   - node.exe cuya línea de comandos pase por remote-ui/ (vite dev/preview, vitest, playwright)
#   - MSBuild/cl/link/ctest/cmake lanzados desde este repositorio, sólo si no existe build/.lock (nadie está compilando);
#     mspdbsrv y VBCSCompiler, sólo si tras eso no queda ningún cl/link vivo.
# Nunca cierra procesos de otras aplicaciones del usuario (TouchDesigner, Reaper, Chrome, UA Connect…).
#
# Uso: powershell -NoProfile -ExecutionPolicy Bypass -File tools/cleanup.ps1 [-DryRun]
#      (o tools/cleanup.sh, que lo invoca desde Git Bash). Salida 0; imprime la RAM antes y después.
#
# WS-330: el padre directo de un test lanzado por un script de otro agente puede haber salido ya (subshell, wrapper,
# `start`), y entonces "sin padre vivo" cerraba un test en curso. Ahora (sin -All) un binario con el padre desaparecido
# NO se cierra mientras tenga menos de -GraceMin minutos (no se puede determinar quién lo lanzó). Los que llevan más de -MaxAgeMin minutos se cierran siempre (colgados). -All sigue cerrando todo.
# -NamePattern (patrones -like separados por comas) sustituye los nombres vigilados y desactiva el resto de reglas
# (node de remote-ui, builds, helpers del compilador): sirve para pruebas con procesos sustitutos.
param([switch]$DryRun, [switch]$All, [int]$MaxAgeMin = 30, [int]$GraceMin = 5, [string]$NamePattern = '')

# Con varios agentes en paralelo (hallazgo WS-056): un binario backlinedsp-*/workstage-* sólo se considera huérfano si su proceso padre
# ya no existe (la shell o el ctest que lo lanzó terminaron) o si lleva más de MaxAgeMin minutos (test colgado). Los que
# tienen padre vivo y son recientes son tests de otro agente en curso: se listan como "en uso" y no se tocan. -All los
# cierra todos (sólo cuando se sabe que no hay nadie más trabajando).
# WS-330: "sin padre vivo" sólo cuenta si el proceso lleva al menos -GraceMin minutos (5 por defecto); antes, un test
# cuyo padre intermedio (subshell, wrapper) había salido se cerraba al instante aunque el script que lo lanzó siguiera
# vivo. Subir por la cadena de padres no sirve: el eslabón desaparecido corta la cadena, y Windows no la reconstruye.
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent $PSScriptRoot
$lock = Join-Path $repo 'build\.lock'
$repoRx = [regex]::Escape($repo)
$repoRxSlash = [regex]::Escape(($repo -replace '\\', '/'))
$now = Get-Date
$alivePids = @{}
foreach ($gp in Get-Process) { $alivePids[[int]$gp.Id] = $true }

$namePatterns = @('workstage-*', 'backlinedsp-*')
$onlyPattern = $false
if ($NamePattern) { $namePatterns = @($NamePattern -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ }); $onlyPattern = $true }
function Test-OwnName($n) { foreach ($pt in $namePatterns) { if ($n -like $pt) { return $true } }; return $false }

# Instantánea de procesos (pid de Windows) para subir por la cadena de padres sin consultar uno a uno.
$procById = @{}
$allProcs = @(Get-CimInstance Win32_Process)
foreach ($ap in $allProcs) { $procById[[int]$ap.ProcessId] = $ap }

function Test-Orphan($p) {
    $ppid = [int]$p.ParentProcessId
    $parentAlive = $alivePids.ContainsKey($ppid)
    if ($parentAlive) {
        # pid reutilizado: si el "padre" nació después que el hijo, no es su padre.
        $parent = $procById[$ppid]
        if ($parent -and $parent.CreationDate -and $p.CreationDate -and $parent.CreationDate -gt $p.CreationDate) { $parentAlive = $false }
    }
    $ageMin = if ($p.CreationDate) { ($now - $p.CreationDate).TotalMinutes } else { 0 }
    if ($ageMin -gt $MaxAgeMin) { return ("lleva {0:N0} min" -f $ageMin) }
    if (-not $parentAlive) {
        # Padre directo desaparecido (WS-330): ¿sigue vivo el script que lo lanzó? No se puede saber; protegido mientras sea joven.
        if ($ageMin -lt $GraceMin) { $script:inUseReason = ("padre desaparecido, dentro de la gracia: {0:N1} < {1} min" -f $ageMin, $GraceMin); return $null }
        return 'sin padre vivo'
    }
    $script:inUseReason = ("padre vivo ({0}), {1:N1} < {2} min" -f $ppid, $ageMin, $MaxAgeMin)
    return $null
}

function Get-FreeRam {
    $os = Get-CimInstance Win32_OperatingSystem
    [pscustomobject]@{ FreeGB = [math]::Round($os.FreePhysicalMemory / 1MB, 1); TotalGB = [math]::Round($os.TotalVisibleMemorySize / 1MB, 1) }
}

$before = Get-FreeRam
Write-Output ("RAM antes: {0} GB libres de {1} GB" -f $before.FreeGB, $before.TotalGB)

$buildNames = @('MSBuild.exe', 'cl.exe', 'link.exe', 'ctest.exe', 'cmake.exe')
$lockHeld = Test-Path $lock
if ($lockHeld) { Write-Output "build/.lock presente: no se tocan procesos de compilación (alguien está compilando)." }

$victims = @()
$inUse = @()
$protected = @()
foreach ($p in $allProcs) {
    $name = $p.Name
    $cmd = [string]$p.CommandLine
    $why = $null
    $own = Test-OwnName $name
    if ($own) { $why = 'binario propio' }
    elseif ($onlyPattern) { continue }
    elseif ($name -eq 'node.exe' -and $cmd -match 'remote-ui') { $why = 'node de remote-ui' }
    elseif (-not $lockHeld -and ($buildNames -contains $name) -and ($cmd -match $repoRx -or $cmd -match $repoRxSlash)) { $why = 'build huérfano de este repo' }
    if (-not $why) { continue }
    $row = [pscustomobject]@{ Id = $p.ProcessId; Name = $name; MB = [math]::Round($p.WorkingSetSize / 1MB); Why = $why }
    if ($own) {
        # Regla tras el aviso del 2026-11-06 (WS-112): el dueño tenía abierta la app de la beta.4 (zip fuera del repo) y
        # este script la habría cerrado por edad. Un binario backlinedsp que NO viene de build/ de este repo (instalado, zip
        # de releases/, otra copia) es del dueño y no se toca nunca, ni con -All. Lo mismo si tiene ventana principal
        # visible y no se pidió -All: una app en uso no es un test colgado.
        $exe = [string]$p.ExecutablePath
        $fromBuild = $exe -and ($exe -match ($repoRx + '\\build\\') -or $exe -match ($repoRxSlash + '/build/'))
        if (-not $fromBuild) { $row.Why = "$why (fuera de build/: del dueño, no se toca)"; $protected += $row; continue }
        $gp = Get-Process -Id $p.ProcessId -ErrorAction SilentlyContinue
        if (-not $All -and $gp -and $gp.MainWindowHandle -ne 0) { $row.Why = "$why (con ventana: en uso, no se toca)"; $protected += $row; continue }
    }
    if ($All) { $victims += $row; continue }
    $orphan = Test-Orphan $p
    if ($orphan) { $row.Why = "$why ($orphan)"; $victims += $row } else { $row.Why = "$why ($script:inUseReason)"; $inUse += $row }
}

if ($protected.Count -gt 0) {
    Write-Output "Protegidos (del dueño o con ventana): no se tocan nunca."
    $protected | Format-Table -AutoSize Id, Name, MB, Why | Out-String | Write-Output
}
if ($inUse.Count -gt 0) {
    Write-Output "En uso por otro agente (padre vivo y < $MaxAgeMin min, o padre desaparecido y < $GraceMin min): no se tocan. Usa -All si sabes que nadie más trabaja."
    $inUse | Format-Table -AutoSize Id, Name, MB, Why | Out-String | Write-Output
}
if ($victims.Count -eq 0) {
    Write-Output "Sin procesos propios huérfanos."
} else {
    $victims | Sort-Object MB -Descending | Format-Table -AutoSize Id, Name, MB, Why | Out-String | Write-Output
    if (-not $DryRun) {
        foreach ($v in $victims) {
            try { Stop-Process -Id $v.Id -Force -ErrorAction Stop; Write-Output ("cerrado {0} ({1})" -f $v.Name, $v.Id) }
            catch { Write-Output ("no se pudo cerrar {0} ({1}): {2}" -f $v.Name, $v.Id, $_.Exception.Message) }
        }
    }
}

# Servidores auxiliares del compilador: sólo cuando no queda ningún cl/link vivo (de nadie).
if (-not $lockHeld -and -not $DryRun -and -not $onlyPattern) {
    Start-Sleep -Milliseconds 500
    $compilersAlive = @(Get-Process -Name 'cl', 'link', 'MSBuild' -ErrorAction SilentlyContinue)
    if ($compilersAlive.Count -eq 0) {
        foreach ($helper in Get-Process -Name 'mspdbsrv', 'VBCSCompiler' -ErrorAction SilentlyContinue) {
            try { Stop-Process -Id $helper.Id -Force -ErrorAction Stop; Write-Output ("cerrado {0} ({1})" -f $helper.Name, $helper.Id) } catch {}
        }
    }
}

$after = Get-FreeRam
Write-Output ("RAM después: {0} GB libres de {1} GB" -f $after.FreeGB, $after.TotalGB)
if ($after.FreeGB -lt 6) {
    Write-Output "AVISO: menos de 6 GB libres. No lanzar builds ni subagentes nuevos hasta liberar memoria."
}
exit 0
