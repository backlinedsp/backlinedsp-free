# WS-259 / ADR-0019: convierte un archivo en una unidad C++ con sus bytes (se ejecuta con `cmake -P` en el build).
# Variables: IN (archivo de entrada), OUT (.cpp de salida), SYMBOL (nombre del arreglo; `<SYMBOL>_size` guarda su tamaño).
file(READ "${IN}" _hex HEX)
file(SIZE "${IN}" _size)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){16})" "\\1\n" _bytes "${_bytes}")
file(WRITE "${OUT}"
"// Generado por cmake/BacklineDSPEmbedFile.cmake (WS-259). No editar ni versionar.
extern const unsigned char ${SYMBOL}[];
extern const unsigned long long ${SYMBOL}_size;
const unsigned char ${SYMBOL}[] = {
${_bytes}0x00};
const unsigned long long ${SYMBOL}_size = ${_size}ULL;
")
