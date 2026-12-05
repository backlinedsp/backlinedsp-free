# 1. Instalación

## Windows

*Free: instalador y zip.*

BacklineDSP Free llega en dos formas. Elija una.

En la beta 0.10.0-beta.3 la instalación silenciosa del instalador no se pudo comprobar en el equipo de prueba. Si el
asistente no aparece o falla, use el zip, que sí pasó la comprobación.

### Instalador (recomendado)

1. Abra `BacklineDSP-Free-<versión>-win64.exe` con doble clic.
2. Siga el asistente, que está en español. Acepte la licencia para continuar.
3. La carpeta por defecto es `%LOCALAPPDATA%\Programs\BacklineDSP Free`. No pide permisos de administrador.
   El asistente permite cambiar a una instalación para todos los usuarios.
4. Puede crear un acceso directo en el escritorio. El instalador asocia los archivos `.backline` a BacklineDSP y no cambia la asociación de `.wstage` de Workstage.

**BacklineDSP se instala al lado de Workstage.** Es un producto nuevo, con su propia entrada en «Aplicaciones instaladas». No actualiza, no modifica ni desinstala Workstage. Si tenía Workstage instalado, puede quitarlo cuando quiera (ver «Desinstalar»).

Si el asistente no aparece en unos segundos, cierre otros instaladores que tenga abiertos y vuelva a intentarlo.

El instalador no abre la aplicación ni busca plugins. Los plugins se buscan desde la biblioteca, como se explica en el capítulo 3.

### Zip

1. Descomprima `BacklineDSP-Free-<versión>-win64.zip` en la carpeta que prefiera.
2. Abra `backlinedsp-free.exe` desde esa carpeta.

El zip incluye el ejecutable, la herramienta de línea de comandos `backlinedsp-cli.exe`, el remoto web y los avisos de licencia.

Aunque el zip no se instale, los datos se guardan igual en `%LOCALAPPDATA%\BacklineDSP`. Un modo portable que guarde los datos
junto al ejecutable **pendiente en esta beta**. Mientras tanto, para que la aplicación guarde sus datos en otra carpeta, defina la variable de entorno `BACKLINEDSP_DATA_DIR` con su ruta antes de abrirla (capítulo 9).

### Datos de Workstage (primer arranque)

Si ya usaba Workstage, al abrir BacklineDSP por primera vez se trasladan sus datos. Si existe la carpeta `%LOCALAPPDATA%\Workstage` y todavía no existe `%LOCALAPPDATA%\BacklineDSP`, la aplicación mueve la carpeta entera a la nueva: ajustes (`prefs.json`, `ui-prefs.json`), biblioteca de plugins, plantillas, miniaturas, autoguardado y registros. Se hace una sola vez y antes de leer nada de esa carpeta. Según lo que pase, sale uno de estos avisos:

- **Movida**: «Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage ya no los encontrará.»
- **Parcial**: «Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP, menos: <archivos> [y N más]. Siguen en Workstage; se reintentará al abrir BacklineDSP.»
- **Pospuesta** (con Workstage abierto): «Workstage sigue abierto: ciérralo y vuelve a abrir BacklineDSP para traer tus ajustes.»

Las sesiones `.wstage` no se mueven: siguen donde estén y se importan al abrirlas (capítulo 2).

### Aviso de SmartScreen

La beta no está firmada digitalmente. Windows muestra un aviso de SmartScreen al abrir el instalador o el ejecutable.
Pulse "Más información" y, si quiere continuar, "Ejecutar de todas formas".
Los textos exactos pueden variar según la versión de Windows.

### Comprobación opcional

Para técnicos. Desde una consola, en la carpeta de la aplicación:

```
backlinedsp-free.exe --headless --selftest
```

El comando devuelve 0 si el motor arranca y responde.

### Desinstalar

- Instalador: "Configuración" > "Aplicaciones" > "BacklineDSP Free" > "Desinstalar".
- Zip: borre la carpeta descomprimida.
- Workstage (si lo tiene instalado): "Configuración" > "Aplicaciones" > "Workstage Free" > "Desinstalar". Es la entrada de Workstage; BacklineDSP tiene la suya.

Desinstalar no borra los datos de `%LOCALAPPDATA%\BacklineDSP`, que contienen sesiones y preferencias.
Bórrelos a mano sólo si ya no los necesita.

## macOS

El paquete para Mac es un `.dmg` (`BacklineDSP-Free-<versión>-macos-universal.dmg`) **sin firmar por Apple**. Su validación en un Mac está **pendiente en esta beta**. La primera vez, macOS no lo abre con un doble clic (macOS 15 o posterior):

1. Arrastre «BacklineDSP Free» a la carpeta Aplicaciones y ábralo con doble clic. Cuando macOS avise de que no pudo verificarlo, pulse «Listo» (no «Mover al basurero»).
2. Abra Ajustes del Sistema > Privacidad y seguridad. En el apartado «Seguridad» verá un mensaje sobre «BacklineDSP Free» con el botón «Abrir igualmente». Púlselo.
3. Confirme con su contraseña o Touch ID. Después, la aplicación se abre como cualquier otra.

El botón «Abrir igualmente» sólo aparece un rato después del intento del paso 1; si no lo ve, repita el paso 1. La alternativa con Terminal está en `tools/packaging/macos/LEEME-mac.txt`.

Las opciones de arranque (densidad y tema) están en el capítulo 6, en "Arrancar con opciones".

## Requisitos resumidos

| Elemento | Windows (beta) |
|---|---|
| Interfaz de audio | Driver ASIO o WASAPI |
| Formatos de plugin | VST3 y CLAP. LV2 **pendiente en esta beta** |
| Tablet o teléfono para el remoto | Navegador moderno en la misma red local (capítulo 15) |

Versión del manual: 0.10.0-beta.26