// WS-093: el indicador `thumbnail` de `plugins.catalog[]` se proyecta a revisiones por tipo de plugin (sin tocar
// PluginDescription). Sin red ni motor. Nombres de TEST_CASE sólo ASCII (ctest en Windows).

#include "backlinedsp/ui/rack/StateProjection.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp;
using namespace backlinedsp::ui;

TEST_CASE("ws093 projection: catalog thumbnail revisions are read per plugin type, with and without image",
          "[ws093][projection]")
{
    const std::string doc = R"({"plugins": [
      {"format": "VST3", "uid": "con-imagen", "name": "A", "thumbnail": {"revision": 1761751200123, "width": 640, "height": 462}},
      {"format": "CLAP", "uid": "sin-imagen", "name": "B", "thumbnail": null},
      {"format": "VST3", "uid": "sin-campo", "name": "C"},
      {"format": "VST3", "uid": "revision-cero", "name": "D", "thumbnail": {"revision": 0, "width": 1, "height": 1}},
      {"format": "VST3", "uid": "revision-rara", "name": "E", "thumbnail": {"revision": "x"}},
      {"format": "NOEXISTE", "uid": "formato-malo", "thumbnail": {"revision": 5}},
      {"format": "AU", "uid": "otra", "name": "F", "thumbnail": {"revision": 77, "width": 320, "height": 240}}
    ]})";
    const auto revisions = parseCatalogThumbnailRevisions(doc);
    REQUIRE(revisions.size() == 2);
    PluginRef withImage;
    withImage.format = PluginFormatId::Vst3;
    withImage.uid = "con-imagen";
    CHECK(revisions.at(catalogThumbnailKey(withImage)) == 1761751200123ULL);
    PluginRef other;
    other.format = PluginFormatId::AudioUnit;
    other.uid = "otra";
    CHECK(revisions.at(catalogThumbnailKey(other)) == 77);
    for (const char* uid : {"sin-imagen", "sin-campo", "revision-cero", "revision-rara", "formato-malo"})
    {
        PluginRef ref;
        ref.format = PluginFormatId::Vst3;
        ref.uid = uid;
        CHECK(revisions.count(catalogThumbnailKey(ref)) == 0);
    }
    // El resto del catálogo se proyecta igual que antes: el indicador no cambia PluginDescription.
    CHECK(parsePluginCatalog(doc).size() == 6);
}

TEST_CASE("ws093 projection: the thumbnail key tells formats apart and garbage gives nothing", "[ws093][projection]")
{
    PluginRef a;
    a.format = PluginFormatId::Vst3;
    a.uid = "mismo";
    PluginRef b = a;
    b.format = PluginFormatId::Clap;
    CHECK(catalogThumbnailKey(a) != catalogThumbnailKey(b));
    CHECK(parseCatalogThumbnailRevisions("basura").empty());
    CHECK(parseCatalogThumbnailRevisions("{}").empty());
    CHECK(parseCatalogThumbnailRevisions(R"({"plugins": 3})").empty());
}
