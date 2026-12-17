# 12. Plantillas y copia de cadenas

Para no montar la misma cadena dos veces, el menú "⋯" de cada canal tiene tres acciones: **Copiar cadena a…**,
**Guardar como plantilla…** y **Aplicar plantilla…**. Se deciden en un panel dentro de la ventana. No se abre ninguna ventana
del sistema.

![Menú «⋯» del canal con las acciones de plantilla](../versiones/img/0.10.0-beta.3/05-menu-canal-normal-oscuro.png)

## Copiar una cadena

1. Pulse "⋯" en el canal de origen y elija **Copiar cadena a…**. El panel dice cuántos plugins son y la latencia que suman.
2. Elija el canal de destino. Los que no admiten la copia aparecen con "no permitido".
3. Si el destino ya tiene plugins, elija **Añadir al final** o **Reemplazar**, o pulse **Cancelar**. Reemplazar quita antes los
   plugins del destino. Si el destino está vacío, la copia se hace directamente.

![«Copiar cadena a…»: elegir el canal de destino](../versiones/img/0.10.0-beta.3/05-copiar-cadena-destinos-normal-oscuro.png)

![«Copiar cadena a…»: añadir al final, reemplazar o cancelar](../versiones/img/0.10.0-beta.3/05-copiar-cadena-confirmar-normal-oscuro.png)

Se copia cada plugin con su estado y sus parámetros, en el mismo orden.

- **Deshacer.** Con **Añadir al final**, la copia se deshace de una vez con Ctrl+Z (Cmd+Z en Mac). La barra dice, por ejemplo,
  "Deshacer: copiar la cadena (2 plugins)". **Reemplazar no se puede deshacer.**
- **No se permite** la copia, y el motivo aparece en un aviso, si:
  - el modo SHOW está activo;
  - el destino tiene routing libre, porque se edita en la vista Cadena;
  - el origen está vacío.
- **Presupuesto de latencia.** Si el total supera el presupuesto del destino, la copia no se bloquea. BacklineDSP avisa y pide
  confirmar. Capítulo 13.

## Guardar una cadena como plantilla

1. Pulse **⋯ > Guardar como plantilla…**.
2. Escriba un nombre. Es obligatorio y no puede repetir el de otra plantilla. BacklineDSP propone el nombre del canal y la
   fecha. Si quiere, escriba también una descripción. El panel recuerda cuántos plugins son y la latencia.
3. Pulse **Guardar**. Un aviso confirma que la plantilla está guardada.

![«Guardar como plantilla…» con nombre, descripción y resumen](../versiones/img/0.10.0-beta.3/05-plantilla-guardar-normal-oscuro.png)

La plantilla incluye el estado de cada plugin tal como está en ese momento, aunque acabe de ajustarlo: el motor se lo pide a
cada plugin al guardar. Se guarda como un archivo `.RfxChain` en la carpeta de datos de BacklineDSP, en la subcarpeta de
plantillas. Así puede llevarlo a otro equipo o abrirlo en Reaper.

- Los plugins VST3, CLAP y AU llevan su estado. Si un plugin no entrega su estado, la plantilla se guarda sin él y el aviso
  lo nombra.
- Guardar una plantilla funciona también con el modo SHOW activo, porque sólo lee la cadena.

## Aplicar una plantilla

- **Desde el canal**: pulse **⋯ > Aplicar plantilla…**, elija la plantilla y el canal de destino.
- **Desde la biblioteca**: abra **Plugins** y pulse el segmento **Plantillas**. Cada plantilla trae botones "Aplicar a: 1 · Voz,
  2 · Voz 2…".

![Segmento «Plantillas» del cajón de biblioteca](../versiones/img/0.10.0-beta.3/05-plantillas-cajon-normal-oscuro.png)

![«Aplicar plantilla…» desde el menú del canal](../versiones/img/0.10.0-beta.3/05-plantilla-aplicar-normal-oscuro.png)

Si la plantilla usa plugins que no están instalados en este equipo, el panel los lista. Entonces puede elegir **Aplicar sin
los ausentes** o **Aplicar todo**. En el segundo caso, los ausentes quedan como huecos vacíos.

Después, si el canal ya tiene plugins, BacklineDSP pregunta **Añadir al final** o **Reemplazar**, como al copiar. La plantilla
se aplica siempre al final de la cadena. No funciona con el modo SHOW activo.

## Gestionar las plantillas

En **Ajustes > Plugins > Plantillas de canal** puede:

- **Renombrar** una plantilla. El archivo conserva su nombre.
- **Quitar**, con dos toques: borra también el archivo `.RfxChain`.
- **Importar .RfxChain…**: trae una cadena de Reaper de otro equipo. BacklineDSP la copia y lista sus plugins.
- **Mostrar en el explorador**: abre la carpeta de plantillas.

Importar y mostrar la carpeta no están disponibles con el modo SHOW activo. Capítulo 9.

## Pendiente en esta beta

- **Reemplazar no se puede deshacer**: el motor no devuelve el plugin reemplazado.
- **Títulos y fechas recortados**: en escritorio, el título del panel "Copiar cadena a…" y la fecha de las plantillas en
  "Aplicar plantilla…" pueden cortarse con «…».

Versión del manual: 0.10.0-beta.26