// WS-198 (c1-CA4): canario del manejador de `std::terminate` de la interfaz. Instala `installUiCrashHandler` con la
// carpeta que recibe (argv[1], temporal) y lanza una excepción que nadie captura. Quien lo lanza (Ws198cTests)
// comprueba que el proceso termina con código distinto de 0 y que la carpeta contiene `ui-crash-*.txt` con el texto de
// la excepción.
//
// Sin diálogos del sistema: SEM_NOGPFAULTERRORBOX y, en el CRT, ni mensaje de abort ni informe de fallo. Sin ventanas,
// sin motor, sin red; escribe sólo en la carpeta recibida.

#include "backlinedsp/ui/UiCrashHandler.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

int main(int argc, char** argv)
{
#if defined(_WIN32)
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    if (argc < 2)
    {
        std::fputs("uso: backlinedsp-terminate-canary <carpeta>\n", stderr);
        return 2;
    }
    backlinedsp::ui::installUiCrashHandler(argv[1]);
    throw std::runtime_error("WS198c canary: excepcion sin capturar a proposito");
}
