# third_party

Esta carpeta **no contiene código de terceros**. Todas las dependencias (JUCE 8, CLAP, Catch2 y las que se
añadan) llegan por `FetchContent` con versión fija (tag o commit), declaradas en
`cmake/WorkstageDependencies.cmake`. Se descargan al configurar (`cmake --preset <x>`) dentro de
`build/<preset>/_deps/`, que está ignorado por git.

Reglas:
- Nunca `latest` ni ramas: siempre un tag o un commit concreto.
- Toda dependencia nueva se anota en las notas de dependencias del proyecto y en un ADR.
- No copiar fuentes de terceros aquí salvo acuerdo explícito y registro de licencia.
