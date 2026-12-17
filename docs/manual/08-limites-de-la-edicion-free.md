# 8. Límites y ediciones

BacklineDSP Free es gratuita y de código abierto (AGPLv3). No limita la cantidad de canales ni de plugins, ni la calidad del audio. Sólo admite un remoto (tablet) a la vez.

## Límites de esta beta

| Recurso | Límite Free | Qué pasa al superarlo |
|---|---|---|
| Canales | sin límite | No hay límite de cantidad: con muchos canales y plugins sube el uso de CPU (capítulo 13). |
| Instancias de plugin | sin límite | Igual: el límite real es la CPU y la latencia de la cadena. |
| Remotos (tablets) | 1 a la vez | La segunda tablet muestra "Sólo 1 remoto en Free". |

La aplicación de escritorio y la herramienta de línea de comandos, en la misma máquina, no cuentan como remoto.

## Qué no incluye esta beta

- Formato LV2: **pendiente en esta beta**.
- Formato AU: sólo en macOS, **pendiente en esta beta**.
- Instalación para macOS: **pendiente en esta beta**. Llegará con el primer DMG.
- Instalación silenciosa del `.exe` de Windows: no se pudo comprobar en esta beta. Use el zip si el instalador falla (capítulo 1).
- Recuperación del autoguardado: la aplicación ya avisa y ofrece «Volver a la versión guardada» (capítulo 2). **Pendiente de
  verificar con plugins reales**: que abrir la carátula de un plugin no ensucie una sesión limpia.
- Reemplazar un plugin sin poder deshacerlo: el motor no devuelve el plugin reemplazado, así que **Reemplazar** no se puede deshacer.
  Se aborda en la 1.1.
- Remoto que funcione sin red: **pendiente en esta beta**.
- Mediciones con la interfaz de audio real (la prueba de loopback con cable y la latencia de la cadena medida con la
  interfaz): **pendiente de verificar con interfaz de audio**. Ver los capítulos 2 y 13.

Versión del manual: 0.10.0-beta.26