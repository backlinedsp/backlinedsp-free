// WS-313: la API de i18n sólo se usa desde el hilo dueño (el que fijó el idioma). Una llamada desde otro hilo se
// cuenta y avisa una sola vez por proceso; sigue devolviendo el texto. Los tests funcionan igual en Release y Debug
// (en Debug se desactiva el assert con setThreadViolationFatalForTests).
#include "backlinedsp/i18n/I18n.h"
#include "backlinedsp/i18n/detail/Testing.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace i18n = backlinedsp::i18n;

namespace
{
struct Fixture
{
    std::vector<std::string> warnings;

    Fixture()
    {
        i18n::resetForTests(); // este hilo pasa a ser el dueño
        i18n::detail::setThreadViolationFatalForTests(false);
        i18n::detail::resetThreadViolationsForTests();
        i18n::setWarningHandler([this](std::string_view m) { warnings.emplace_back(m); });
    }
    ~Fixture()
    {
        i18n::detail::setThreadViolationFatalForTests(false); // como lo deja el listener de la suite
        i18n::detail::resetThreadViolationsForTests();
        i18n::resetForTests();
    }
};

bool mentionsThreadRule(const std::vector<std::string>& warnings)
{
    int n = 0;
    for (const auto& w : warnings)
        if (w.find("WS-313") != std::string::npos)
            ++n;
    return n == 1;
}
} // namespace

TEST_CASE("ws313 owner thread calls do not warn", "[i18n][ws313]")
{
    Fixture f;
    REQUIRE(i18n::setLanguage("en"));
    (void)i18n::tr("app.nonexistent.key.ws313");
    (void)i18n::has("app.nonexistent.key.ws313");
    (void)i18n::language();
    CHECK(i18n::detail::threadViolationCountForTests() == 0);
    for (const auto& w : f.warnings)
        CHECK(w.find("WS-313") == std::string::npos);
}

TEST_CASE("ws313 other thread warns once and still returns the text", "[i18n][ws313]")
{
    Fixture f;
    REQUIRE(i18n::setLanguage("es"));
    const std::string expected = i18n::tr("app.nonexistent.key.ws313");

    std::string fromOther;
    std::thread t(
        [&]
        {
            fromOther = i18n::tr("app.nonexistent.key.ws313");
            (void)i18n::tr("app.nonexistent.key.ws313");
        });
    t.join();

    CHECK(fromOther == expected);
    CHECK(i18n::detail::threadViolationCountForTests() == 2); // cuenta todas las llamadas
    CHECK(mentionsThreadRule(f.warnings));                    // pero avisa una sola vez
}

TEST_CASE("ws313 setLanguage from another thread is a violation and keeps the owner", "[i18n][ws313]")
{
    Fixture f;
    bool changed = true;
    std::thread t([&] { changed = i18n::setLanguage("en"); });
    t.join();
    CHECK(changed); // sigue funcionando
    CHECK(i18n::detail::threadViolationCountForTests() == 1);
    CHECK(mentionsThreadRule(f.warnings));

    // El dueño sigue siendo este hilo: no avisa.
    i18n::detail::resetThreadViolationsForTests();
    (void)i18n::language();
    CHECK(i18n::detail::threadViolationCountForTests() == 0);
}

TEST_CASE("ws313 resetForTests moves the owner to the calling thread", "[i18n][ws313]")
{
    Fixture f;
    std::thread t([] { i18n::resetForTests(); });
    t.join();
    i18n::detail::resetThreadViolationsForTests();
    (void)i18n::language(); // el dueño ahora es el hilo ya terminado: este hilo es ajeno
    CHECK(i18n::detail::threadViolationCountForTests() == 1);
}

TEST_CASE("ws313 setWarningHandler and the test hook are watched too", "[i18n][ws313]")
{
    Fixture f;
    std::thread t(
        [&]
        {
            i18n::setWarningHandler(nullptr);
            i18n::detail::setEmbeddedLanguagesForTests("{}");
        });
    t.join();
    CHECK(i18n::detail::threadViolationCountForTests() == 2);
}

TEST_CASE("ws313 reportThreadViolations describes the case and returns the count", "[i18n][ws313]")
{
    Fixture f;
    CHECK(i18n::detail::reportThreadViolations("a case", nullptr) == 0);
    std::thread t([] { (void)i18n::language(); });
    t.join();
    std::FILE* out = std::tmpfile();
    REQUIRE(out != nullptr);
    CHECK(i18n::detail::reportThreadViolations("my case", out) == 1);
    std::rewind(out);
    char buf[256]{};
    const auto n = std::fread(buf, 1, sizeof(buf) - 1, out);
    std::fclose(out);
    const std::string text(buf, n);
    CHECK(text.find("my case") != std::string::npos);
    CHECK(text.find("1 vez") != std::string::npos);
}

// Demostración del cableado del listener (WS-313): oculto; con `backlinedsp-tests "[.ws313-demo]"` el caso termina
// con 70.
TEST_CASE("ws313 demo violation ends the run with 70", "[.ws313-demo]")
{
    std::thread t([] { (void)i18n::tr("app.nonexistent.key.ws313"); });
    t.join();
}
