/**
 * @file AnimuraUnitTests.cpp
 * @brief Unit tests for Animura `.animod` command-line, IPC, and shell helpers.
 */

#include <CommandLine.hpp>
#include <FileAssociation.hpp>

#include <QDir>
#include <QFileInfo>
#include <QStringList>

#include <iostream>
#include <string>

namespace {

int g_failures = 0;

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

QString expectedAbsolute(const QString& path) {
    return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
}

void testQuotingHelpers() {
    const std::wstring spaced = L"C:\\Program Files\\Animura\\Animura.exe";
    CHECK(animura::file_association::buildOpenCommand(spaced)
          == L"\"C:\\Program Files\\Animura\\Animura.exe\" \"%1\"");
    CHECK(animura::file_association::buildOpenCommand(
              L"\"C:\\Program Files\\Animura\\Animura.exe\"")
          == L"\"C:\\Program Files\\Animura\\Animura.exe\" \"%1\"");
    CHECK(animura::file_association::buildIconLocation(spaced)
          == L"\"C:\\Program Files\\Animura\\Animura.exe\",-102");
    CHECK(animura::file_association::buildIconLocation(L"").empty());
    CHECK(animura::file_association::buildOpenCommand(L"").empty());
}

void testArgumentParsing() {
    using animura::command_line::parseArguments;

    const auto startup = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("--startup"),
    });
    CHECK(startup.startup);
    CHECK(startup.packagePath.isEmpty());
    CHECK(!startup.registerFileAssociation);
    CHECK(!startup.unregisterFileAssociation);

    const QString spacedPath =
        QStringLiteral("C:\\Users\\Test User\\My Packages\\Cool Module.animod");
    const auto opened = parseArguments({
        QStringLiteral("Animura.exe"),
        spacedPath,
    });
    CHECK(opened.packagePath == expectedAbsolute(spacedPath));
    CHECK(!opened.startup);

    const auto multiple = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("--startup"),
        QStringLiteral("--unknown"),
        spacedPath,
        QStringLiteral("ignored.txt"),
    });
    CHECK(multiple.startup);
    CHECK(multiple.packagePath == expectedAbsolute(spacedPath));

    const auto quoted = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("\"C:\\Users\\Test User\\Quoted Package.ANIMOD\""),
    });
    CHECK(quoted.packagePath
          == expectedAbsolute(QStringLiteral("C:\\Users\\Test User\\Quoted Package.ANIMOD")));

    const auto zipFallback = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("C:\\Temp\\Legacy Package.zip"),
    });
    CHECK(zipFallback.packagePath
          == expectedAbsolute(QStringLiteral("C:\\Temp\\Legacy Package.zip")));

    const auto ignored = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("C:\\Temp\\notes.txt"),
        QStringLiteral("--register-file-association"),
    });
    CHECK(ignored.packagePath.isEmpty());
    CHECK(ignored.registerFileAssociation);

    const auto unregister = parseArguments({
        QStringLiteral("Animura.exe"),
        QStringLiteral("--unregister-file-association"),
    });
    CHECK(unregister.unregisterFileAssociation);
    CHECK(!unregister.registerFileAssociation);
}

void testIpcProtocol() {
    using namespace animura::command_line;

    const QByteArray showFrame = encodeShowRequest();
    CHECK(showFrame.endsWith('\n'));
    const IpcRequest show = decodeRequest(showFrame);
    CHECK(show.valid);
    CHECK(show.show);
    CHECK(show.packagePath.isEmpty());

    const QString packagePath =
        QStringLiteral("C:\\Users\\Test User\\Packages\\Module \u2013 \u6a21\u5757.animod");
    const QByteArray openFrame = encodeOpenRequest(packagePath);
    CHECK(openFrame.endsWith('\n'));
    const IpcRequest open = decodeRequest(openFrame);
    CHECK(open.valid);
    CHECK(!open.show);
    CHECK(open.packagePath == packagePath);

    const IpcRequest legacy = decodeRequest(QByteArrayLiteral("show"));
    CHECK(legacy.valid);
    CHECK(legacy.show);

    const IpcRequest legacyCrLf = decodeRequest(QByteArrayLiteral("show\r\n"));
    CHECK(legacyCrLf.valid);
    CHECK(legacyCrLf.show);

    CHECK(!decodeRequest(QByteArray()).valid);
    CHECK(!decodeRequest(QByteArrayLiteral("{}")).valid);
    CHECK(!decodeRequest(QByteArrayLiteral("{\"action\":\"open\"}\n")).valid);
    CHECK(!decodeRequest(QByteArrayLiteral("garbage\n")).valid);
}

void testPackageExtensions() {
    using animura::command_line::isPackagePath;
    CHECK(isPackagePath(QStringLiteral("My Module.animod")));
    CHECK(isPackagePath(QStringLiteral("C:\\Temp\\MODULE.ANIMOD")));
    CHECK(isPackagePath(QStringLiteral("Legacy.zip")));
    CHECK(!isPackagePath(QStringLiteral("notes.txt")));
    CHECK(!isPackagePath(QStringLiteral("animod")));
}

} // namespace

int main() {
    testQuotingHelpers();
    testArgumentParsing();
    testIpcProtocol();
    testPackageExtensions();

    if (g_failures != 0) {
        std::cerr << g_failures << " unit test assertion(s) failed.\n";
        return 1;
    }
    std::cout << "All Animura unit tests passed.\n";
    return 0;
}
