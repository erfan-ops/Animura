/**
 * @file main.cpp
 * @brief Application entry point for the Animura live wallpaper engine.
 *
 * Sets up the Qt application shell, enforces single-instance behavior,
 * creates the WallpaperController and WebView2Host, configures the system
 * tray icon, and enters the Qt event loop.
 *
 * ## Startup Sequence
 * 1. Set DLL search directory restrictions for security.
 * 2. Create QApplication and parse `--startup`, installer registration flags,
 *    and an optional `.animod` / `.zip` package argument.
 * 3. Handle installer `--register-file-association` /
 *    `--unregister-file-association` modes without starting the UI.
 * 4. Acquire QLockFile — if already locked, forward a show or open-package
 *    request to the existing instance and exit. This ensures only one
 *    Animura process runs at a time.
 * 5. Ensure the per-user `.animod` association and Open With registration.
 * 6. Construct WallpaperController (scans ./modules/).
 * 7. Construct WebView2Host (creates QWidget window, initializes WebView2,
 *    registers NativeBridge, navigates to the React frontend).
 * 8. Connect WallpaperController signals to WebView2Host::postMessageToJs.
 * 9. Set up QLocalServer to receive show/open-package requests from secondary
 *    launch attempts (including Windows file association launches).
 * 10. Configure the system tray icon with Open/Quit actions.
 * 11. Install a startup package argument, if present, then enter app.exec().
 *
 * ## Tray Behavior
 * The app lives in the system tray — closing the window hides it rather
 * than quitting. "Quit" from the tray menu triggers
 * QCoreApplication::quit(), which fires aboutToQuit → stopWallpaper.
 *
 * When launched with `--startup` (for example by a Windows startup shortcut),
 * the main window stays hidden and the app starts minimized to the system tray.
 */

#include <QApplication>
#include <QSystemTrayIcon>
#include <QMenu>
#include <QAction>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QDir>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QThread>

#include <Windows.h>

#include <WallpaperController.hpp>
#include <WebView2Host.hpp>
#include <Paths.hpp>
#include <AppSettings.hpp>
#include <Logger.hpp>
#include <StartupManager.hpp>
#include <FileAssociation.hpp>
#include <CommandLine.hpp>

namespace {

/** Name used for the QLocalServer/QLocalSocket single-instance channel. */
constexpr const char* kServerName = "AnimuraInstance";

/** Qt resource path to the application icon. */
constexpr const char* kIconPath = ":/icons/icon.ico";

/** Timeout in milliseconds for single-instance socket connection attempts. */
constexpr int         kLockTimeoutMs = 100;

/** Total time to wait for a running instance's IPC server to accept a connection. */
constexpr int         kIpcConnectTimeoutMs = 5000;

/** Time to wait for one complete newline-terminated IPC frame. */
constexpr int         kIpcReadTimeoutMs = 2000;

/**
 * @brief Shows, raises, and activates the main window (or restores it if minimized).
 */
void showMainWindow(QWidget* mainWindow) {
    if (!mainWindow) {
        return;
    }
    if (mainWindow->isMinimized()) {
        mainWindow->showNormal();
    } else {
        mainWindow->show();
    }
    mainWindow->raise();
    mainWindow->activateWindow();
}

/**
 * @brief Validates that a package argument exists, is a file, and is readable.
 *
 * @param packagePath Absolute path to the package file.
 * @return Empty string when valid, otherwise a user-facing error message.
 */
QString validatePackagePath(const QString& packagePath) {
    if (packagePath.isEmpty()) {
        return QStringLiteral("No module package path was provided.");
    }

    const QFileInfo info(packagePath);
    const QString nativePath = QDir::toNativeSeparators(packagePath);
    if (!info.exists()) {
        return QStringLiteral(
            "Package file does not exist or is not accessible: %1").arg(nativePath);
    }
    if (!info.isFile()) {
        return QStringLiteral("Package path is not a file: %1").arg(nativePath);
    }

    QFile file(packagePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QStringLiteral("Package file is not readable: %1 (%2)")
            .arg(nativePath, file.errorString());
    }
    file.close();
    return {};
}

/**
 * @brief Attempts to notify the already-running Animura instance.
 *
 * Connects to the named QLocalServer (retrying briefly while the primary
 * instance finishes initializing) and sends either an open-package request
 * or a show-window request.
 *
 * @param packagePath Package to install in the running instance, or empty
 *                    to just show its window.
 * @return true if the running instance was successfully notified.
 */
bool tryNotifyRunningInstance(const QString& packagePath) {
    QLocalSocket socket;
    const QString serverName = QString::fromLatin1(kServerName);

    QElapsedTimer timer;
    timer.start();
    while (true) {
        socket.connectToServer(serverName);
        if (socket.waitForConnected(kLockTimeoutMs)) {
            break;
        }
        socket.abort();
        if (timer.elapsed() >= kIpcConnectTimeoutMs) {
            return false;
        }
        QThread::msleep(50);
    }

    const QByteArray payload = packagePath.isEmpty()
        ? animura::command_line::encodeShowRequest()
        : animura::command_line::encodeOpenRequest(packagePath);

    if (socket.write(payload) != payload.size()) {
        return false;
    }
    socket.flush();
    if (socket.bytesToWrite() > 0) {
        socket.waitForBytesWritten(kIpcConnectTimeoutMs);
    }
    socket.disconnectFromServer();
    return true;
}

/**
 * @brief Creates and configures the system tray icon.
 *
 * The tray icon provides:
 * - "Open Animura" — shows and raises the main window.
 * - "Quit" — triggers QCoreApplication::quit().
 * - Double-click — shows the main window.
 *
 * @param app        The QApplication instance (parent for the tray icon).
 * @param mainWindow The main QWidget window to show/raise on activation.
 */
void setupTrayIcon(QApplication& app, QWidget* mainWindow) {
    auto* trayIcon = new QSystemTrayIcon(QIcon(kIconPath), &app);
    auto* trayMenu = new QMenu();

    QAction* openAction = trayMenu->addAction("Open Animura");
    QAction* quitAction = trayMenu->addAction("Quit");

    QObject::connect(openAction, &QAction::triggered, [mainWindow]() {
        showMainWindow(mainWindow);
    });

    QObject::connect(quitAction, &QAction::triggered, &app, &QCoreApplication::quit);

    trayIcon->setToolTip("Animura Wallpaper Engine");
    trayIcon->setContextMenu(trayMenu);
    trayIcon->show();

    QObject::connect(trayIcon, &QSystemTrayIcon::activated,
        [mainWindow](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger) {
                showMainWindow(mainWindow);
            }
        });
}

} // namespace

int main(int argc, char* argv[]) {
#if defined(Q_OS_WIN) && QT_VERSION_CHECK(5, 6, 0) <= QT_VERSION && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
    try {
        // Restrict DLL search to system directories for security.
        // Module DLL loading uses explicit LoadLibraryEx flags to allow
        // the module's own directory.
        SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);

        LOG_INFO("Animura starting");
        QApplication app(argc, argv);

        const animura::command_line::ParsedArguments parsedArgs =
            animura::command_line::parseArguments(app.arguments());
        const std::wstring executablePath =
            animura::file_association::currentExecutablePath();

        // ── Installer / uninstaller registration modes ──
        // These modes run without creating the UI, tray icon, or lock file.
        if (parsedArgs.registerFileAssociation
            && parsedArgs.unregisterFileAssociation) {
            LOG_ERROR("Cannot register and unregister file association at the same time");
            return 1;
        }
        if (parsedArgs.registerFileAssociation) {
            std::wstring associationError;
            if (!animura::file_association::registerAssociation(
                    executablePath, &associationError)) {
                LOG_ERROR("Could not register .animod file association: "
                    << QString::fromStdWString(associationError).toStdString());
                return 1;
            }
            LOG_INFO("Registered .animod file association for current user");
            return 0;
        }
        if (parsedArgs.unregisterFileAssociation) {
            std::wstring associationError;
            if (!animura::file_association::unregisterAssociation(
                    executablePath, &associationError)) {
                LOG_ERROR("Could not unregister .animod file association: "
                    << QString::fromStdWString(associationError).toStdString());
                return 1;
            }
            LOG_INFO("Unregistered .animod file association for current user");
            return 0;
        }

        if (!StartupManager::isEnabled()) {
            if(!StartupManager::enable())
                LOG_WARNING("Could not enable startup");
        }

        const bool startedFromStartup = parsedArgs.startup;
        if (startedFromStartup && parsedArgs.packagePath.isEmpty()) {
            LOG_INFO("Started from Windows startup; window will remain hidden in the system tray");
        }

        if (!parsedArgs.packagePath.isEmpty()) {
            LOG_INFO("Command-line module package: "
                << parsedArgs.packagePath.toStdString());
        }

        // ── Single-instance enforcement ──
        const QString lockPath = QDir::temp().absoluteFilePath(QStringLiteral("Animura.lock"));
        QLockFile instanceLock(lockPath);
        instanceLock.setStaleLockTime(0);

        if (!instanceLock.tryLock(kLockTimeoutMs)) {
            // Let the already-running instance bring its window to the front.
            AllowSetForegroundWindow(ASFW_ANY);
            if (tryNotifyRunningInstance(parsedArgs.packagePath))
                return 0;
            LOG_WARNING("Animura is already running but could not be notified");
            if (!startedFromStartup) {
                MessageBoxW(
                    nullptr,
                    L"Animura is already running, but the existing instance could not be reached.",
                    L"Animura",
                    MB_OK | MB_ICONWARNING);
            }
            return 1;
        }

        // Keep the per-user `.animod` Open With registration current for
        // portable installations and for launch after an app update/move.
        {
            std::wstring associationError;
            if (!animura::file_association::registerAssociation(
                    executablePath, &associationError)) {
                LOG_WARNING("Could not register .animod file association: "
                    << QString::fromStdWString(associationError).toStdString());
            }
        }

        // ── Core components ──
        WallpaperController wallpaperController;

        // Initialize application paths and persistent settings.
        Paths::init();
        AppSettings::instance().initialize();

        // Create WebView2 host window (replaces QQmlApplicationEngine).
        // Opening a package is an explicit user action, so only stay hidden
        // for a plain `--startup` launch.
        const bool startHidden = startedFromStartup
            && parsedArgs.packagePath.isEmpty();
        WebView2Host webViewHost(&wallpaperController, startHidden);
        QWidget* mainWindow = webViewHost.widget();

        // Bridge: forward WallpaperController signals to React via WebView2.
        // When a module starts or stops, the React UI updates its button states.
        QObject::connect(
            &wallpaperController, &WallpaperController::runningModuleChanged,
            &webViewHost, [&webViewHost, &wallpaperController]() {
                int moduleId = wallpaperController.getRunningModuleId();
                QJsonObject msg;
                msg["type"] = QStringLiteral("runningModuleChanged");
                msg["moduleId"] = moduleId;
                QJsonDocument doc(msg);
                webViewHost.postMessageToJs(doc.toJson(QJsonDocument::Compact));
            }
        );

        // Bridge: forward catalog changes (e.g., runtime module install) to React.
        // The frontend refreshes the module grid when this message arrives.
        QObject::connect(
            &wallpaperController, &WallpaperController::modulesChanged,
            &webViewHost, [&webViewHost]() {
                QJsonObject msg;
                msg["type"] = QStringLiteral("modulesChanged");
                QJsonDocument doc(msg);
                webViewHost.postMessageToJs(doc.toJson(QJsonDocument::Compact));
            }
        );

        // Bridge: forward attachment state changes to React.
        // The frontend updates the Attach/Detach button label when this arrives.
        QObject::connect(
            &wallpaperController, &WallpaperController::attachedChanged,
            &webViewHost, [&webViewHost, &wallpaperController]() {
                QJsonObject msg;
                msg["type"] = QStringLiteral("attachedChanged");
                msg["attached"] = wallpaperController.getIsAttached();
                QJsonDocument doc(msg);
                webViewHost.postMessageToJs(doc.toJson(QJsonDocument::Compact));
            }
        );

        /**
         * Validates and installs a package through the existing ZIP pipeline,
         * shows the window, and posts toast feedback to the React frontend.
         * Messages are queued by WebView2Host until the UI sends `uiReady`.
         */
        auto processPackage = [&](const QString& rawPath) {
            const QString packagePath =
                animura::command_line::normalizeFileArgument(rawPath);
            const QFileInfo packageInfo(packagePath);
            const QString displayName = packageInfo.fileName().isEmpty()
                ? packagePath
                : packageInfo.fileName();

            showMainWindow(mainWindow);

            QString error = validatePackagePath(packagePath);
            if (error.isEmpty()) {
                error = wallpaperController.installModuleFromPath(packagePath);
            }

            const bool success = error.isEmpty();
            QString message;
            if (success) {
                message = QStringLiteral(
                    "Module package \"%1\" installed successfully.").arg(displayName);
                LOG_INFO("Module package installed: " << displayName.toStdString());
            } else {
                message = QStringLiteral("Could not install \"%1\": %2")
                    .arg(displayName, error);
                LOG_ERROR("Module package installation failed: "
                    << message.toStdString());
            }

            QJsonObject result;
            result["type"] = QStringLiteral("moduleInstallResult");
            result["success"] = success;
            result["message"] = message;
            webViewHost.postMessageToJs(
                QJsonDocument(result).toJson(QJsonDocument::Compact));
        };

        // ── Startup wallpaper restore ──
        // If the user has enabled auto-restore, attempt to start the
        // wallpaper that was running when the application last exited.
        if (AppSettings::instance().restoreLastWallpaper()) {
            const std::string lastId = AppSettings::instance().lastUsedWallpaperID();
            int idx = wallpaperController.findModuleIndexById(lastId);
            if (idx >= 0) {
                wallpaperController.startWallpaper(idx);
            } else {
                // The saved wallpaper ID no longer exists — disable
                // auto-restore so we don't keep failing on every launch.
                AppSettings::instance().setRestoreLastWallpaper(false);
            }
        }

        // ── Single-instance server ──
        // Receives show and open-package frames from secondary launch attempts.
        QLocalServer singleInstanceServer;
        QObject::connect(&singleInstanceServer, &QLocalServer::newConnection,
            [&singleInstanceServer, mainWindow, &processPackage]() {
                std::unique_ptr<QLocalSocket> client(
                    singleInstanceServer.nextPendingConnection());
                if (!client) return;

                QByteArray frame;
                QElapsedTimer readTimer;
                readTimer.start();
                while (!frame.contains('\n')
                       && readTimer.elapsed() < kIpcReadTimeoutMs) {
                    frame += client->readAll();
                    if (frame.contains('\n')) {
                        break;
                    }
                    if (!client->waitForReadyRead(100)
                        && client->state() == QLocalSocket::UnconnectedState) {
                        frame += client->readAll();
                        break;
                    }
                }

                const animura::command_line::IpcRequest request =
                    animura::command_line::decodeRequest(frame);
                if (request.valid) {
                    if (!request.packagePath.isEmpty()) {
                        processPackage(request.packagePath);
                    } else if (request.show) {
                        showMainWindow(mainWindow);
                    }
                }
                client->disconnectFromServer();
            });
        if (!singleInstanceServer.listen(QString::fromLatin1(kServerName))) {
            LOG_WARNING("Could not start single-instance IPC server");
        }

        // The app lives in the tray — closing the window hides it, does not quit.
        app.setQuitOnLastWindowClosed(false);
        app.setWindowIcon(QIcon(kIconPath));

        setupTrayIcon(app, mainWindow);

        // Install a package passed on the command line (e.g. Windows opening an
        // `.animod` file with Animura as its handler) after the UI, signal
        // bridges, and single-instance server are ready.
        if (!parsedArgs.packagePath.isEmpty()) {
            processPackage(parsedArgs.packagePath);
        }

        return app.exec();
    }
    catch (const std::exception& e) {
        // Top-level exception handler — shows a message box for fatal errors
        // (e.g., "No modules were found", "Modules folder not found!").
        LOG_CRITICAL("Fatal startup exception: " << e.what());
        animura::Logger::instance().flushAll();
        MessageBoxA(nullptr, e.what(), "Error!", MB_OK | MB_ICONERROR);
        return -1;
    }
}
