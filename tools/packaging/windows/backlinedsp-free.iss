; Instalador de BacklineDSP Free (WS-041, renombrado en WS-230 c). Lo compila tools/package.sh con Inno Setup 6 (ISCC.exe), que pasa:
;   /DAppVersion=<versión>  /DSourceDir=<carpeta con backlinedsp-free.exe, backlinedsp-cli.exe, licencias>
;   /DOutputDir=<carpeta de salida>  /DOutputBaseName=BacklineDSP-Free-<versión>-win64
; Por defecto instala por usuario (sin UAC) en %LOCALAPPDATA%\Programs\BacklineDSP Free; el asistente permite elegir
; "para todos los usuarios" (/ALLUSERS en línea de comandos). No escanea plugins ni toca los datos del usuario.
; Instalación silenciosa de prueba:  <instalador>.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=<carpeta>
;
; WS-230 (R6 del dueño): BacklineDSP se instala AL LADO de Workstage, como producto nuevo. Este instalador NO modifica nada de la
; instalación antigua (ni su carpeta, ni su entrada de desinstalación, ni la asociación .wstage ni su registro) y no la
; desinstala. Los AppId antiguos son producto retirado y NO se reutilizan:
;   Workstage Free, producto retirado: no reutilizar  {6F1D3C52-7A94-4B7E-9C0A-5E2B8D41F7A3}
;   Workstage Free (instalador de prueba), retirado: no reutilizar  {B7E4A0D9-3C1F-4E58-A6D2-0F9C8B15E7C4}
; La asociación de .backline usa el ProgID BacklineDSP.Session (la de .wstage sigue siendo de Workstage).
;
; Instalador de PRUEBA (WS-138): con /DTestInstaller=1 (lo pasa `tools/package.sh --test-installer`) usa otro AppId
; (/DAppId=<guid>, por defecto uno propio de pruebas), otro nombre, otro grupo del menú y NO toca la asociación .backline
; ni el acceso directo del escritorio. Así `test-install-silent.sh` puede instalar y desinstalar sin tocar una instalación
; real de BacklineDSP Free (mismo AppId = misma entrada de desinstalación y mismas claves de registro: incidente 2026-11-06).
;
; Instalador de PRUEBA del aviso «BacklineDSP sigue en marcha» (WS-207). Se activa con las tres definiciones juntas:
;   /DWsTestAppId=<guid con {{ inicial>  /DWsTestDir=<carpeta de destino, dentro de un temporal>  /DWsTestProcess=<nombre.exe>
; Implica TestInstaller y además: AppId propio (nunca el de producción: es un #error), nombre propio, destino fijo,
; SIN iconos del menú ni del escritorio, sin asociaciones, sin [Run]; y vigila el proceso WsTestProcess (un señuelo
; inocuo) en lugar de backlinedsp-free.exe / backlinedsp-cli.exe. /DWsTestKeepExisting=1 añade onlyifdoesntexist al exe
; para simular que el exe de destino no se sustituyó. /DWsDumpScript=<archivo> guarda el script ya preprocesado (auditoría).
; Sin esas definiciones el script produce exactamente el instalador de producción.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef SourceDir
  #error Falta /DSourceDir=<carpeta con los archivos a empaquetar>
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#define ProdAppId "{{194357EA-DACB-4A6C-BECC-3DB541CE9876}"
#define RetiredWorkstageAppId "{{6F1D3C52-7A94-4B7E-9C0A-5E2B8D41F7A3}"
#define RetiredWorkstageTestAppId "{{B7E4A0D9-3C1F-4E58-A6D2-0F9C8B15E7C4}"
#ifdef WsTestAppId
  #ifndef WsTestDir
    #error WsTestAppId exige tambien /DWsTestDir y /DWsTestProcess
  #endif
  #ifndef WsTestProcess
    #error WsTestAppId exige tambien /DWsTestDir y /DWsTestProcess
  #endif
  #if WsTestAppId == ProdAppId
    #error WsTestAppId no puede ser el AppId de produccion
  #endif
  #if (WsTestAppId == RetiredWorkstageAppId) || (WsTestAppId == RetiredWorkstageTestAppId)
    #error WsTestAppId no puede ser un AppId de Workstage (producto retirado: la instalacion antigua no se toca)
  #endif
  #define TestInstaller 1
  #define AppId WsTestAppId
  #define AppDisplayName "BacklineDSP Free WS-207 prueba"
  #define WatchedProcesses WsTestProcess
#else
  #define WatchedProcesses "backlinedsp-free.exe|backlinedsp-cli.exe"
#endif
#ifdef WsTestAppId
#elif defined(TestInstaller)
  #ifndef AppId
    #define AppId "{{5AF3EA9F-4990-40BF-8CB1-1300C71ACEC6}"
  #endif
  #define AppDisplayName "BacklineDSP Free (instalador de prueba)"
#else
  #ifndef AppId
    #define AppId "{{194357EA-DACB-4A6C-BECC-3DB541CE9876}"
  #endif
  #define AppDisplayName "BacklineDSP Free"
#endif
#ifndef OutputBaseName
  #define OutputBaseName "BacklineDSP-Free-" + AppVersion + "-win64"
#endif

[Setup]
; GUID propio de BacklineDSP Free (producto nuevo, WS-230 c) (por defecto, arriba); no cambiarlo entre versiones (identifica la instalación para
; actualizar/desinstalar). El instalador de prueba usa otro (ver la cabecera).
AppId={#AppId}
AppName={#AppDisplayName}
AppVersion={#AppVersion}
AppVerName={#AppDisplayName} {#AppVersion}
AppPublisher=BacklineDSP
#ifdef WsTestDir
DefaultDirName={#WsTestDir}
#else
DefaultDirName={autopf}\{#AppDisplayName}
#endif
DefaultGroupName={#AppDisplayName}
UninstallDisplayIcon={app}\backlinedsp-free.exe
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#ifdef TestInstaller
ChangesAssociations=no
#else
ChangesAssociations=yes
#endif
DisableProgramGroupPage=yes
LicenseFile={#SourceDir}\LICENSE
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseName}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
RestartIfNeededByRun=no
; El instalador NO cierra ni mata procesos (WS-207): los detecta en PrepareToInstall y avisa; ver [Code]
CloseApplications=no
AllowNoIcons=yes

[Languages]
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"

[Messages]
; WS-230 (R6): BacklineDSP se instala al lado de Workstage; la instalación antigua no se toca.
spanish.WelcomeLabel2=Este programa instalará [name/ver] en su sistema.%n%nSi tiene instalado Workstage Free, no se modifica ni se desinstala: puede quitarlo cuando quiera desde «Aplicaciones instaladas» de Windows. Sus datos se traen a BacklineDSP la primera vez que arranque.%n%nSe recomienda cerrar las demás aplicaciones antes de continuar.

[Tasks]
#ifndef TestInstaller
Name: "desktopicon"; Description: "Crear un acceso directo en el escritorio"; GroupDescription: "Accesos directos:"; Flags: unchecked
#endif

[Files]
#ifdef WsTestKeepExisting
Source: "{#SourceDir}\backlinedsp-free.exe"; DestDir: "{app}"; Flags: ignoreversion onlyifdoesntexist
#else
Source: "{#SourceDir}\backlinedsp-free.exe"; DestDir: "{app}"; Flags: ignoreversion
#endif
Source: "{#SourceDir}\backlinedsp-cli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\TERMS.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#SourceDir}\DISCLAIMER.md"; DestDir: "{app}"; Flags: ignoreversion
; WS-182: textos íntegros de las licencias de terceros (sin skipifsourcedoesntexist: si faltan, el instalador no se compila).
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\LEEME.txt"; DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "{#SourceDir}\remote-ui\*"; DestDir: "{app}\remote-ui"; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist

[Icons]
#ifndef WsTestAppId
Name: "{autoprograms}\{#AppDisplayName}"; Filename: "{app}\backlinedsp-free.exe"
#endif
#ifndef TestInstaller
Name: "{autodesktop}\BacklineDSP Free"; Filename: "{app}\backlinedsp-free.exe"; Tasks: desktopicon
#endif

[Registry]
#ifndef TestInstaller
; Asociación de .backline (HKA = HKCU en instalación por usuario, HKLM por máquina). Sólo claves de BacklineDSP.
Root: HKA; Subkey: "Software\Classes\.backline"; ValueType: string; ValueName: ""; ValueData: "BacklineDSP.Session"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\BacklineDSP.Session"; ValueType: string; ValueName: ""; ValueData: "Sesión de BacklineDSP"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\BacklineDSP.Session\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\backlinedsp-free.exe,0"
Root: HKA; Subkey: "Software\Classes\BacklineDSP.Session\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\backlinedsp-free.exe"" --session=""%1"""
#endif

[Run]
; Petición del dueño (2026-11-06): casilla «Abrir BacklineDSP Free» en la última página, junto a la de LEEME.txt.
; skipifsilent: la instalación silenciosa (test-install-silent.sh) no arranca la app ni escanea plugins.
; runasoriginaluser: si el instalador se elevó, la app arranca con el usuario normal (datos en su %LOCALAPPDATA%).
; El instalador de prueba no ofrece abrir la app: usaría la carpeta de datos real del usuario (QA de WS-138).
#ifndef TestInstaller
Filename: "{app}\backlinedsp-free.exe"; Description: "{cm:LaunchProgram,BacklineDSP Free}"; Flags: nowait postinstall skipifsilent runasoriginaluser
#endif

; Los datos del usuario (%LOCALAPPDATA%\BacklineDSP) no se borran al desinstalar.

[Code]
// WS-207: no instalar a medias con BacklineDSP en marcha. Nada de esto cierra ni mata procesos: sólo mira y avisa.
// Límites documentados: no se ven procesos de otro usuario ni elevados (WMI/ExecutablePath); la consulta WMI no tiene
// límite de tiempo propio (si el servicio WMI se cuelga, el instalador espera lo que tarde Windows en responder).
const
  WatchedProcesses = '{#WatchedProcesses}';
  ExpectedExeSha256 = '{#GetSHA256OfFile(SourceDir + "\backlinedsp-free.exe")}';

var
  VerifyFailed: Boolean;

function GetLongPathNameW(lpszShortPath: String; lpszLongPath: String; cchBuffer: DWORD): DWORD;
  external 'GetLongPathNameW@kernel32.dll stdcall';
procedure ExitProcess(ExitCode: Integer);
  external 'ExitProcess@kernel32.dll stdcall';

// Forma larga de una ruta (resuelve nombres 8.3). Si la ruta aún no existe, se normaliza el trozo existente más largo.
function LongPath(const Path: String): String;
var
  Buf: String;
  R: DWORD;
  Parent, Leaf: String;
begin
  Result := Path;
  if Path = '' then Exit;
  SetLength(Buf, 32768);
  R := GetLongPathNameW(Path, Buf, 32768);
  if (R > 0) and (R < 32768) then begin
    SetLength(Buf, R);
    Result := Buf;
    Exit;
  end;
  Parent := ExtractFileDir(Path);
  Leaf := ExtractFileName(Path);
  if (Parent <> '') and (Parent <> Path) and (Leaf <> '') then
    Result := AddBackslash(LongPath(Parent)) + Leaf;
end;

// Devuelve en Found la lista «nombre (pid) ruta» de los procesos vigilados cuya ruta está dentro de Dir.
// Result = False si la comprobación no se pudo hacer (excepción de WMI): entonces se instala como hasta ahora.
function ScanRunningProcesses(const Dir: String; var Found: String): Boolean;
var
  Locator, Service, Items, Item: Variant;
  Names, Name, Prefix, ExePath: String;
  P, I: Integer;
begin
  Result := False;
  Found := '';
  Prefix := Lowercase(AddBackslash(RemoveBackslash(LongPath(Dir))));
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Service := Locator.ConnectServer('.', 'root\cimv2');
    Names := WatchedProcesses;
    while Names <> '' do begin
      P := Pos('|', Names);
      if P = 0 then begin
        Name := Names;
        Names := '';
      end else begin
        Name := Copy(Names, 1, P - 1);
        Names := Copy(Names, P + 1, Length(Names));
      end;
      Items := Service.ExecQuery('SELECT ProcessId, ExecutablePath FROM Win32_Process WHERE Name = ''' + Name + '''');
      for I := 0 to Items.Count - 1 do begin
        Item := Items.ItemIndex(I);
        ExePath := '';
        if not VarIsNull(Item.ExecutablePath) then ExePath := LongPath(Item.ExecutablePath);
        if (ExePath <> '') and (Pos(Prefix, Lowercase(ExePath)) = 1) then
          Found := Found + #13#10 + '  ' + Name + ' (pid ' + IntToStr(Item.ProcessId) + ') ' + ExePath;
      end;
    end;
    Result := True;
  except
    Log('WS-207: no se pudo comprobar si BacklineDSP está en marcha (' + GetExceptionMessage + '); se instala sin esa comprobación.');
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Found: String;
  Answer: Integer;
begin
  Result := '';
  repeat
    if not ScanRunningProcesses(WizardDirValue, Found) then Exit;
    if Found = '' then begin
      Log('WS-207: ningún proceso de BacklineDSP en marcha dentro de ' + WizardDirValue + '.');
      Exit;
    end;
    Log('WS-207: BacklineDSP sigue en marcha dentro de ' + WizardDirValue + ':' + Found);
    if WizardSilent then begin
      Log('WS-207: modo silencioso, no se instala (salida distinta de 0).');
      Result := 'BacklineDSP sigue en marcha; ciérralo y repite la instalación.' + Found;
      Exit;
    end;
    Answer := MsgBox('BacklineDSP sigue en marcha. Ciérralo y pulsa Reintentar. ' +
      'Si no ves su ventana, el motor sigue vivo: termina backlinedsp-free.exe en el Administrador de tareas.' + #13#10 + Found,
      mbError, MB_RETRYCANCEL);
    if Answer <> IDRETRY then begin
      Log('WS-207: el usuario cancela; no se ha tocado nada.');
      Result := 'Instalación cancelada: BacklineDSP sigue en marcha. No se ha cambiado nada.';
      Exit;
    end;
  until False;
end;

// Tras copiar (ssPostInstall): el backlinedsp-free.exe de destino debe ser el de este instalador (huella SHA-256).
// Si no, nunca un «Completado» falso. Modo normal: error y la página final dice que NO se completó (CurPageChanged).
// Modo silencioso: sale con código 20 (Abort y las excepciones aquí los traga Inno y terminaría con 0), tras borrar
// en lo posible la carpeta temporal propia. No se deshace lo ya copiado.
procedure CurStepChanged(CurStep: TSetupStep);
var
  Actual: String;
begin
  if CurStep <> ssPostInstall then Exit;
  Actual := GetSHA256OfFile(ExpandConstant('{app}\backlinedsp-free.exe'));
  if CompareText(Actual, ExpectedExeSha256) = 0 then begin
    Log('WS-207: verificación posterior correcta (SHA-256 de backlinedsp-free.exe coincide).');
    Exit;
  end;
  VerifyFailed := True;
  Log('WS-207: VERIFICACIÓN FALLIDA: backlinedsp-free.exe instalado (' + Actual + ') no es el del instalador (' + ExpectedExeSha256 + ').');
  if WizardSilent then begin
    Log('WS-207: modo silencioso, salida 20 (la instalación no se completó).');
    DelTree(ExpandConstant('{tmp}'), True, True, True);
    ExitProcess(20);
  end;
  MsgBox('La instalación no se completó: el backlinedsp-free.exe de la carpeta de destino no es el de esta versión. ' +
    'Cierra BacklineDSP y vuelve a ejecutar el instalador.', mbError, MB_OK);
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpFinished) and VerifyFailed then begin
    WizardForm.FinishedHeadingLabel.Caption := 'La instalación NO se completó';
    WizardForm.FinishedLabel.Caption :=
      'El backlinedsp-free.exe de la carpeta de destino no es el de esta versión (probablemente seguía en marcha). ' +
      'Cierra BacklineDSP por completo (Administrador de tareas, pestaña Detalles) y ejecuta el instalador de nuevo.';
    WizardForm.RunList.Visible := False;
  end;
end;

#ifdef WsDumpScript
#expr SaveToFile(WsDumpScript)
#endif
