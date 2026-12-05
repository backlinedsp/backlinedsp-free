// WS-087: lógica de las carpetas de escaneo (sin JUCE): normalización de rutas, añadir y quitar, duplicados, carpetas
// que no existen, persistencia en plugin-library.json (archivo antiguo y dañado) y texto de lo encontrado.
// Sólo carpetas temporales propias. Nombres de TEST_CASE sólo ASCII (ctest/Windows).

#include "Ws087Support.h"
#include "backlinedsp/ui/rack/PluginLibraryLogic.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>

using namespace backlinedsp;
using namespace backlinedsp::ui;
namespace fs = std::filesystem;

TEST_CASE("ws087 logic: folder paths are normalized to forward slashes without trailing slash", "[ws087][logic]")
{
    CHECK(normalizeFolderPath("D:\\Plugins\\VST3\\") == "D:/Plugins/VST3");
    CHECK(normalizeFolderPath("  \"D:/Plugins\"  ") == "D:/Plugins");
    CHECK(normalizeFolderPath("D:\\") == "D:/");
    CHECK(normalizeFolderPath("/") == "/");
    CHECK(normalizeFolderPath("/Volumes/Audio//Plugins/") == "/Volumes/Audio/Plugins");
    CHECK(normalizeFolderPath("\\\\servidor\\audio\\vst") == "//servidor/audio/vst");
    CHECK(normalizeFolderPath("   ").empty());
}

TEST_CASE("ws087 logic: add and remove keep the list in order and reject duplicates", "[ws087][logic]")
{
    ws087::TempDir tmp;
    const auto a = tmp.folder("discoA");
    const auto b = tmp.folder("discoB");
    LibraryPrefs prefs; // sin carpeta: sólo en memoria
    CHECK(prefs.scanFolders().empty());

    CHECK(prefs.addScanFolder(a) == AddFolderResult::Added);
    CHECK(prefs.addScanFolder(b + "/") == AddFolderResult::Added); // la barra final se quita
    CHECK(prefs.scanFolders() == std::vector<std::string>{a, b});

    CHECK(prefs.addScanFolder(a) == AddFolderResult::Duplicate);
    CHECK(prefs.addScanFolder(fs::path(a).make_preferred().string()) == AddFolderResult::Duplicate); // con "\"
#if defined(_WIN32) || defined(__APPLE__)
    auto upper = a;
    for (auto& c : upper)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    CHECK(prefs.addScanFolder(upper) == AddFolderResult::Duplicate); // el sistema de archivos no distingue mayúsculas
#endif
    CHECK(prefs.scanFolders().size() == 2);

    CHECK(prefs.removeScanFolder(a));
    CHECK_FALSE(prefs.removeScanFolder(a)); // ya no está
    CHECK(prefs.scanFolders() == std::vector<std::string>{b});
}

TEST_CASE("ws087 logic: missing, empty and non-folder paths are rejected with their reason", "[ws087][logic]")
{
    ws087::TempDir tmp;
    LibraryPrefs prefs;
    CHECK(prefs.addScanFolder("") == AddFolderResult::Empty);
    CHECK(prefs.addScanFolder("   ") == AddFolderResult::Empty);
    CHECK(prefs.addScanFolder((tmp.path / "no-existe").generic_string()) == AddFolderResult::Missing);
    const auto file = tmp.path / "archivo.txt";
    std::ofstream(file) << "x";
    CHECK(prefs.addScanFolder(file.generic_string()) == AddFolderResult::NotAFolder);
    CHECK(prefs.scanFolders().empty());

    CHECK(scanFolderStatus(tmp.path.generic_string()) == FolderStatus::Ok);
    CHECK(scanFolderStatus((tmp.path / "no-existe").generic_string()) == FolderStatus::Missing);
    CHECK(scanFolderStatus(file.generic_string()) == FolderStatus::NotAFolder);
    CHECK(describeFolderStatus(FolderStatus::Ok).empty());
    CHECK(describeFolderStatus(FolderStatus::Missing).find("disco desconectado") != std::string::npos);
    CHECK(describeAddFolderResult(AddFolderResult::Duplicate) == "Esa carpeta ya está en la lista");
}

TEST_CASE("ws087 logic: folders persist in plugin-library.json next to favorites and survive a reload",
          "[ws087][logic][prefs]")
{
    ws087::TempDir tmp;
    const auto data = tmp.path / "datos";
    const auto a = tmp.folder("discoA");
    const auto b = tmp.folder("discoB");
    {
        LibraryPrefs prefs(data);
        prefs.toggleFavorite({PluginFormatId::Vst3, "uid-1"});
        CHECK(prefs.addScanFolder(a) == AddFolderResult::Added);
        CHECK(prefs.addScanFolder(b) == AddFolderResult::Added);
        CHECK(prefs.removeScanFolder(a));
    }
    CHECK(fs::exists(data / "plugin-library.json"));
    CHECK_FALSE(fs::exists(data / "plugin-library.json.tmp")); // escritura atómica: sin restos

    LibraryPrefs again(data);
    REQUIRE(again.load());
    CHECK(again.scanFolders() == std::vector<std::string>{b});
    CHECK(again.isFavorite({PluginFormatId::Vst3, "uid-1"})); // el resto de preferencias sigue intacto

    std::ifstream in(data / "plugin-library.json");
    const auto json = nlohmann::json::parse(in);
    CHECK(json.at("scanFolders").size() == 1);
    CHECK(json.at("version") == 1);
}

TEST_CASE("ws087 logic: an old file without scanFolders loads and a damaged one leaves the list empty",
          "[ws087][logic][prefs]")
{
    ws087::TempDir tmp;
    {
        std::ofstream out(tmp.path / "plugin-library.json");
        out << R"({"version":1,"favorites":[{"format":"VST3","uid":"x"}],"recent":[]})";
    }
    LibraryPrefs old(tmp.path);
    REQUIRE(old.load());
    CHECK(old.scanFolders().empty());
    CHECK(old.isFavorite({PluginFormatId::Vst3, "x"}));

    {
        std::ofstream out(tmp.path / "plugin-library.json", std::ios::trunc);
        out << "{esto no es json";
    }
    LibraryPrefs broken(tmp.path);
    CHECK_FALSE(broken.load());
    CHECK(broken.scanFolders().empty());
    // Tras un archivo dañado se puede seguir añadiendo: la siguiente escritura lo repara.
    const auto a = tmp.folder("discoA");
    CHECK(broken.addScanFolder(a) == AddFolderResult::Added);
    LibraryPrefs repaired(tmp.path);
    REQUIRE(repaired.load());
    CHECK(repaired.scanFolders() == std::vector<std::string>{a});

    {
        std::ofstream out(tmp.path / "plugin-library.json", std::ios::trunc);
        out << R"({"version":1,"scanFolders":[42,"","D:\\Mis Plugins\\",null,"D:/Mis Plugins"]})";
    }
    LibraryPrefs odd(tmp.path);
    REQUIRE(odd.load());
    CHECK(odd.scanFolders() == std::vector<std::string>{"D:/Mis Plugins"}); // basura fuera, duplicado fuera
}

TEST_CASE("ws087 logic: a saved folder that disappeared stays listed but is left out of the scan", "[ws087][logic]")
{
    ws087::TempDir tmp;
    const auto here = tmp.folder("aqui");
    const auto gone = (tmp.path / "desconectado").generic_string();
    {
        std::ofstream out(tmp.path / "plugin-library.json");
        out << nlohmann::json{{"version", 1}, {"scanFolders", {gone, here}}}.dump();
    }
    LibraryPrefs prefs(tmp.path);
    REQUIRE(prefs.load());
    CHECK(prefs.scanFolders() == std::vector<std::string>{gone, here}); // se conserva (¿el disco volverá?)
    CHECK(usableScanFolders(prefs) == std::vector<std::string>{here});  // pero no se manda al escáner

    fs::create_directories(gone); // el disco vuelve
    CHECK(usableScanFolders(prefs) == std::vector<std::string>{gone, here});
}

TEST_CASE("ws087 logic: found plugins are counted per format under each folder", "[ws087][logic]")
{
    ws087::StubLibrary lib;
    lib.addPlugin("D:/Plugins", "A", PluginFormatId::Vst3);
    lib.addPlugin("D:/Plugins/Sub", "B", PluginFormatId::Vst3);
    lib.addPlugin("D:/Plugins", "C", PluginFormatId::Clap);
    lib.addPlugin("D:/PluginsViejos", "D", PluginFormatId::Vst3); // prefijo parecido, otra carpeta
    lib.addPlugin("E:/Otro", "E", PluginFormatId::Clap);

    CHECK(describeFolderFound(lib.catalog(), "D:/Plugins") == "2 VST3 · 1 CLAP");
    CHECK(describeFolderFound(lib.catalog(), "D:\\Plugins\\") == "2 VST3 · 1 CLAP");
    CHECK(describeFolderFound(lib.catalog(), "D:/PluginsViejos") == "1 VST3");
    CHECK(describeFolderFound(lib.catalog(), "F:/Vacia").empty());
    CHECK(describeFolderFound({}, "D:/Plugins").empty());
}

TEST_CASE("ws087 logic: the catalog from the protocol has no absolutePath so ref.path is used when it is absolute",
          "[ws087][logic]")
{
    std::vector<PluginDescription> catalog(3);
    catalog[0].ref = {PluginFormatId::Vst3, "a", "A", "V", "1",
                      "D:/Plugins/A.vst3"}; // el motor: ruta real fuera de raíces
    catalog[1].ref = {PluginFormatId::Vst3,   "b", "B", "V", "1",
                      "$VST3/Estandar/B.vst3"}; // dentro de una raíz simbólica
    catalog[2].ref = {PluginFormatId::Clap, "c", "C", "V", "1", "D:/Plugins/C.clap"};
    CHECK(describeFolderFound(catalog, "D:/Plugins") == "1 VST3 · 1 CLAP");
    CHECK(describeFolderFound(catalog, "D:/Plugins/Otra").empty());
}

TEST_CASE("ws087 logic: the standard folders are listed with the formats they cover", "[ws087][logic]")
{
    const auto folders = standardScanFolders();
    REQUIRE_FALSE(folders.empty());
    for (const auto& f : folders)
    {
        CHECK_FALSE(f.path.empty());
        CHECK_FALSE(f.formats.empty());
        CHECK(f.path.find('\\') == std::string::npos); // ya normalizadas
    }
    CHECK(std::any_of(folders.begin(), folders.end(),
                      [](const StandardScanFolder& f) { return f.formats.find("VST3") != std::string::npos; }));
}
