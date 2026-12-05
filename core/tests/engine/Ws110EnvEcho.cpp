// Proceso hijo de prueba de WS-110: imprime los argumentos que recibió y el valor de BACKLINEDSP_ENGINE_TOKEN, y sale.
// Sirve para comprobar que EngineProcess pasa la llave por el entorno y nunca por la línea de comandos.

#define _CRT_SECURE_NO_WARNINGS

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    std::printf("ARGS=");
    for (int i = 1; i < argc; ++i)
        std::printf("[%s]", argv[i]);
    const char* token = std::getenv("BACKLINEDSP_ENGINE_TOKEN");
    std::printf("\nTOKEN=%s\n", token ? token : "(ninguno)");
    std::fflush(stdout);
    return 0;
}
