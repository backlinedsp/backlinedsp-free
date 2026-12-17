// WS-334 (a2): i18n::trJson compone una clave del motor con un objeto JSON de argumentos. Catálogo real (`engine.*`),
// en español; sin ventanas ni dispositivos. Nombres de TEST_CASE en ASCII (ctest/Windows).
#include "backlinedsp/i18n/I18n.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace i18n = backlinedsp::i18n;

TEST_CASE("ws334 trJson: form, plural by count and up to two levels of cause", "[i18n][ws334]")
{
    i18n::resetForTests();
    SECTION("form picks key.<form>")
    {
        CHECK(i18n::trJson("engine.notice.plugin.loadFailed", R"({"form":"noCause","plugin":"Faulty"})") ==
              "No se pudo cargar Faulty. Suena en seco.");
    }
    SECTION("a cause is composed first and enters as text")
    {
        const auto text =
            i18n::trJson("engine.notice.plugin.loadFailed",
                         R"({"plugin":"Faulty","cause":{"code":"plugin.rejected","args":{"count":2,"rate":96000}}})");
        CHECK(text == "No se pudo cargar Faulty: no acepta 2 canales a 96000 Hz. Suena en seco.");
    }
    SECTION("a text cause (plugin or loader text) goes as it is")
    {
        const auto text =
            i18n::trJson("engine.notice.plugin.loadFailed", R"({"plugin":"Faulty","cause":"uid VST3 no válido"})");
        CHECK(text == "No se pudo cargar Faulty: uid VST3 no válido. Suena en seco.");
    }
    SECTION("two levels of causes compose and a third gives nullopt (fase 4)")
    {
        CHECK(i18n::trJson("engine.notice.plugin.loadFailed",
                           R"({"plugin":"F","cause":{"code":"plugin.rejected","args":{"count":1,"rate":1,)"
                           R"("inner":{"code":"plugin.duplicate"}}}})")
                  .has_value());
        CHECK_FALSE(
            i18n::trJson("engine.notice.plugin.loadFailed",
                         R"({"plugin":"F","cause":{"code":"plugin.rejected","args":{"count":1,"rate":1,)"
                         R"("inner":{"code":"plugin.duplicate","args":{"deep":{"code":"plugin.duplicate"}}}}}})")
                .has_value());
    }
    SECTION("an integer called count chooses the plural")
    {
        CHECK(i18n::trJson("engine.cause.plugin.rejected", R"({"count":1,"rate":48000})") ==
              "no acepta 1 canal a 48000 Hz");
        CHECK(i18n::trJson("engine.cause.plugin.rejected", R"({"count":3,"rate":48000})") ==
              "no acepta 3 canales a 48000 Hz");
    }
}

TEST_CASE("ws334 trJson: braces inside a text argument come out literal", "[i18n][ws334]")
{
    i18n::resetForTests();
    // Un plugin llamado «{count}» o «{cause}»: el valor se copia sin volver a leerse como plantilla.
    CHECK(i18n::trJson("engine.notice.plugin.noState", R"({"plugin":"{count}"})") ==
          "{count} no entregó su estado: se conserva el último conocido.");
    CHECK(i18n::trJson("engine.notice.plugin.loadFailed", R"({"plugin":"{cause}","cause":"{plugin}"})") ==
          "No se pudo cargar {cause}: {plugin}. Suena en seco.");
}

TEST_CASE("ws334 trJson: anything missing gives nullopt", "[i18n][ws334]")
{
    i18n::resetForTests();
    CHECK_FALSE(i18n::trJson("engine.notice.no.such.key", R"({"plugin":"X"})").has_value());
    // El marcador {cause} no tiene argumento.
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.loadFailed", R"({"plugin":"Faulty"})").has_value());
    // Una causa que no existe.
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.loadFailed",
                             R"({"plugin":"Faulty","cause":{"code":"plugin.nope","args":{}}})")
                    .has_value());
    // JSON ilegible, vacío o que no es un objeto.
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.noState", "{\"plugin\":").has_value());
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.noState", "").has_value());
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.noState", "[1,2]").has_value());
    // `count` que no es un número: nullopt siempre, también en una clave sin plural.
    CHECK_FALSE(i18n::trJson("engine.cause.plugin.rejected", R"({"count":"2","rate":48000})").has_value());
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.noState", R"({"plugin":"X","count":"2"})").has_value());
    CHECK_FALSE(i18n::trJson("engine.notice.plugin.noState", R"({"plugin":"X","count":null})").has_value());
    // Con todo en su sitio sí compone.
    CHECK(i18n::trJson("engine.notice.plugin.noState", R"({"plugin":"Faulty"})") ==
          "Faulty no entregó su estado: se conserva el último conocido.");
}
