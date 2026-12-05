// WS-230 (d): lógica pura de los dos avisos que nombran a Workstage a propósito (migración de datos e importación de
// una sesión antigua) y de los diálogos de abrir/guardar sesión. Sin JUCE. Nombres de TEST_CASE sólo ASCII.

#include "backlinedsp/ui/rack/AppShellLogic.h"
#include "backlinedsp/ui/rack/EngineNotices.h"

#include <catch2/catch_test_macros.hpp>

using namespace backlinedsp::ui;

TEST_CASE("ws230d import text names the new file and says the original is untouched", "[ws230][ws230d][notices]")
{
    CHECK(textSessionImported("C:/Users/a/Documents/BacklineDSP/Gira oto\xC3\xB1o.backline") ==
          "Esta sesi\xC3\xB3n es de Workstage. Al guardar se crear\xC3\xA1 \xC2\xABGira oto\xC3\xB1o.backline\xC2\xBB. "
          "El archivo .wstage original no se modifica.");
    // Barra invertida de Windows y nombre sin carpeta.
    CHECK(textSessionImported("C:\\Datos\\bar.backline")
              .find("\xC2\xAB"
                    "bar.backline\xC2\xBB") != std::string::npos);
    CHECK(textSessionImported("solo.backline").find("\xC2\xABsolo.backline\xC2\xBB") != std::string::npos);
}

TEST_CASE("ws230d import notice appears once per opened session and goes away on save", "[ws230][ws230d][notices]")
{
    EngineNoticeMemory memory;
    // Sin importación: nada que mostrar, y se pide quitar el aviso por si lo hubiera.
    auto none = planSessionImportNotice("s1", "", "C:/a/b.backline", memory);
    CHECK_FALSE(none.show.has_value());
    CHECK(none.clear);

    auto first = planSessionImportNotice("s1", "C:/a/b.wstage", "C:/a/b.backline", memory);
    REQUIRE(first.show.has_value());
    CHECK(first.show->key == kKeySessionImport);
    CHECK(first.show->kind == EngineNoticeKind::SessionImport);
    CHECK_FALSE(first.show->warning); // informativo
    CHECK(first.show->text == textSessionImported("C:/a/b.backline"));
    CHECK_FALSE(first.clear);

    // Mismo archivo, misma sesión abierta: no se repite (aunque el estado se refresque mil veces).
    CHECK_FALSE(planSessionImportNotice("s1", "C:/a/b.wstage", "C:/a/b.backline", memory).show.has_value());
    // Otra sesión abierta (otro id), aunque sea el mismo archivo: vuelve a avisar.
    CHECK(planSessionImportNotice("s2", "C:/a/b.wstage", "C:/a/b.backline", memory).show.has_value());
    // Al guardar, `importedFrom` queda vacío: se quita; abrir la antigua otra vez avisa de nuevo.
    CHECK(planSessionImportNotice("s2", "", "C:/a/b.backline", memory).clear);
    CHECK(planSessionImportNotice("s2", "C:/a/b.wstage", "C:/a/b.backline", memory).show.has_value());
}

TEST_CASE("ws230d data notice shows each migration code once, whichever way it arrives", "[ws230][ws230d][notices]")
{
    EngineNoticeMemory memory;
    const std::string moved = "Tus ajustes, plugins y plantillas de Workstage se han movido a BacklineDSP. Workstage "
                              "ya no los encontrar\xC3\xA1.";
    auto plan = planDataNotice("data.migrated", moved, false, memory);
    REQUIRE(plan.has_value());
    CHECK(plan->key == kKeyDataMigration);
    CHECK(plan->kind == EngineNoticeKind::DataMigration);
    CHECK_FALSE(plan->warning);
    CHECK(plan->text == moved);
    // Segunda vía (o reconexión): el mismo código no se repite.
    CHECK_FALSE(planDataNotice("data.migrated", moved, false, memory).has_value());
    // Otro código sí (la variante parcial y la pospuesta son avisos de aviso).
    auto postponed = planDataNotice("data.migrationPostponed", "Workstage sigue abierto.", true, memory);
    REQUIRE(postponed.has_value());
    CHECK(postponed->warning);
    CHECK_FALSE(planDataNotice("data.migrationPostponed", "Workstage sigue abierto.", true, memory).has_value());
    // Códigos ajenos o sin texto: nada.
    CHECK_FALSE(planDataNotice("plugin.latencyDiffers", "x", true, memory).has_value());
    CHECK_FALSE(planDataNotice("data.migrationPartial", "", true, memory).has_value());
}

TEST_CASE("ws230d session dialogs default to .backline in Documents/BacklineDSP and open .wstage too",
          "[ws230][ws230d][dialogs]")
{
    const auto spec = sessionFileDialogSpec("C:/Users/a/Documents");
    CHECK(spec.startDir == "C:/Users/a/Documents/BacklineDSP");
    CHECK(spec.openFilters == "*.backline;*.wstage"); // el primero es el filtro por defecto
    CHECK(spec.saveFilters == "*.backline");          // guardar sólo propone .backline
    CHECK(spec.saveExtension == ".backline");
    CHECK(sessionFileDialogSpec("C:\\Users\\a\\Documents\\").startDir == "C:\\Users\\a\\Documents/BacklineDSP");
    CHECK(sessionFileDialogSpec("").startDir == "BacklineDSP");
}
