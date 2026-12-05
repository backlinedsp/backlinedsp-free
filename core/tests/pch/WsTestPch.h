// Cabecera precompilada de los tests (WS-138): sólo lo que casi todos incluyen y que no depende de macros previas.
// Se añade a cada archivo por -FI/-include (cmake/BacklineDSPTestPch.cmake); no hace falta incluirla a mano.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
