# Runtime & Lifecycle Documentation

## Startup Sequence

```
1. main()
   ├─ SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)
   │   └─ DLL search security: restricts to system dirs only
   │
   ├─ QApplication app(argc, argv)
   ├─ Parse args (`--startup`, `--register-file-association`,
   │   `--unregister-file-association`, optional `.animod`/`.zip` path)
   ├─ Installer modes: register/unregister and exit without creating UI
   │
   ├─ QLockFile("Animura.lock")
   │   ├─ If locked → forward show/open-package request via QLocalSocket → exit
   │   └─ If unlocked → continue
   │
   ├─ Ensure per-user `.animod` association + Open With registration
   │
   ├─ WallpaperController wallpaperController
   │   └─ ModuleCatalog("modules") → scans ./modules/ directory
   │       └─ Reads each subdirectory's module.json
   │       └─ Validates all required files exist
   │       └─ Populates m_modules vector
   │
   ├─ WebView2Host webViewHost(&wallpaperController)
   │   ├─ Creates QWidget window
   │   ├─ initWebView2()
   │   │   ├─ CreateCoreWebView2EnvironmentWithOptions
   │   │   ├─ Create NativeBridge(&wallpaperController)
   │   │   ├─ Register bridge as "nativeBridge" host object
   │   │   ├─ Map "animura.modules" virtual host → <exe_dir>\modules\
   │   │   └─ navigateToApp()
   │   │       ├─ Dev mode: Navigate("http://localhost:5173")
   │   │       └─ Production: Map "animura.app" → frontend/dist\
   │   │                      Navigate("https://animura.app/index.html")
   │   └─ QWidget* mainWindow = webViewHost.widget()
   │
   ├─ QObject::connect: runningModuleChanged / modulesChanged / attachedChanged
   ├─ QLocalServer → receives newline-delimited JSON show/open-package frames
   ├─ connect(aboutToQuit → stopWallpaper)
   ├─ setupTrayIcon()
   ├─ If a package path was supplied, validate + install it now
   │   └─ Result message is queued until React sends the `uiReady` handshake
   │
   └─ app.exec() → Qt event loop
```

## Module Loading Sequence

```
User clicks "Start" in SettingsPanel (React)
  → NativeBridge.StartWallpaper(moduleIndex)    [COM call]
  → Qt main thread: WallpaperController::startWallpaper(moduleIndex)

1. validateIndex(moduleIndex)
   └─ Bounds check on m_catalog.modules()

2. validateModuleFiles(info)
   └─ std::filesystem::exists(dll_path, schema_path, settings_path)

3. validateModuleSettings(info)
   └─ Read schema.json + settings.json → parse JSON
   └─ SettingsSchemaValidator::validate(schema, settings, errors)
      ├─ Type checks (int, float, bool, string)
      ├─ Range checks (min, max)
      ├─ Option checks (allowed values)
      └─ Recursive descent through nested objects

4. ensureLibraryLoaded(info, moduleIndex)
   ├─ If same module already loaded → return true (reuse)
   ├─ If different module running → stopWallpaper()
   ├─ m_library.unload()                 // FreeLibrary old DLL
   ├─ m_library.load(dll_path, error)    // LoadLibraryEx new DLL
   │   ├─ LoadLibraryExW(path, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | ...)
   │   └─ GetProcAddress(m_lib, "createModule") → m_createFn
   └─ m_currentModuleId = moduleIndex

5. if (m_running) stopWallpaper()

6. startWorker(info)
   ├─ m_originalWallpaper = GetCurrentWallpaperPath()  // Save for restore
   ├─ m_running = true
   ├─ emit runningModuleChanged()         // → PostWebMessageAsJson → React
   └─ m_worker = std::thread([this, info]() {
        ├─ Read settings.json → json object
        ├─ m_module.reset(m_library.createFn()(settings.dump().c_str()))
        │   └─ DLL's createModule():
        │       ├─ Parse JSON
        │       ├─ Settings::Instance(json).loadFromJson(json)
        │       ├─ new Application(json)
        │       │   ├─ Initialize windowing library
        │       │   ├─ Window → create window, make context current
        │       │   ├─ Load OpenGL function pointers
        │       │   ├─ Renderer → compile shaders, allocate buffers
        │       │   └─ StarSystem, etc.
        │       └─ return pointer
        │
        ├─ if (!m_module) throw "factory returned null"
        ├─ SetWindowLongPtrW(hwnd, GWL_STYLE, WS_VISIBLE)  // Un-hide window
        ├─ m_wallpaperHost->Attach(hwnd)                      // Parent to WorkerW
        └─ m_module->run()
            └─ mainLoop()
                └─ while(running) { update; render; swap; poll; tick; }

        // After run() returns (stop() was called from main thread):
        m_module.reset()   // Destroy module on WORKER thread
      })
```

## Module Shutdown Sequence

### Normal Shutdown (User clicks "Stop" from React)

```
User clicks "Stop" in header or SettingsPanel
  → NativeBridge.StopWallpaper()             [COM call]
  → Qt main thread: WallpaperController::stopWallpaper()

1. Guard: if (!m_running) return

2. if (m_module) {
     ├─ IsWindow(m_module->hwnd())          // Validate HWND still exists
     ├─ SetWindowLongPtrW(hwnd, GWL_STYLE, ~WS_VISIBLE)  // Hide window
     ├─ m_wallpaperHost->Detach()       // Remove from WorkerW
     └─ m_module->stop()                    // Set running = false (atomic)
   }

3. if (m_worker.joinable() && this_thread != m_worker) {
     m_worker.join()                        // Blocks until worker thread exits
   }
   // During join, the worker thread lambda continues:
   //   m_module->run() returns → m_module.reset() destroys module
   //   → All rendering teardown runs on the correct thread

4. m_running = false
   emit runningModuleChanged()              // → PostWebMessageAsJson → React

5. restoreWallpaper()                       // SetWallpaper(m_originalWallpaper)
```

The worker thread owns module destruction. After `run()` returns, the lambda calls `m_module.reset()` on the **same thread** where the module was created. This ensures any rendering library with thread affinity requirements (OpenGL/GLFW, Direct3D, Vulkan) can safely tear down its resources.

---

## Module Package Installation

Modules can be installed at runtime from `.animod` or `.zip` packages without
restarting Animura. Both are ZIP archives and use the exact same pipeline.

```
User clicks "Add Module" in the React frontend
  → NativeBridge.InstallModule()                    [COM call → Qt main thread]
  → QFileDialog opens, filtered to *.animod / *.zip
  → User selects a package

WallpaperController::installModuleFromPath(packagePath):

  1. ZipExtractor::HasEntry(zip, "module.json")       [verify at ZIP root]
  2. ZipExtractor::ReadFile(zip, "module.json")       [read directly into memory]
  3. Parse JSON, validate "id" field
  4. ModuleCatalog::hasModuleId(id)                   [duplicate check]
  5. ZipExtractor::ExtractAll(zip, modules/<id>/)      [synchronous extraction]
  6. Read extracted module.json, validate all fields
  7. Verify referenced files (DLL, schema, settings, preview) exist
  8. ModuleCatalog::addModule(info)                   [update catalog]
  9. emit modulesChanged()                            [→ PostWebMessageAsJson → React]

React updates:
  → onBackendMessage({type: "modulesChanged"})
  → getModulesList() → setModules(list)
  → ModuleGrid re-renders with the new module visible
```

### Key Properties
- **No restart required** — the catalog is updated in-place and the frontend refreshes immediately.
- **Synchronous extraction** — uses minizip-ng; no Shell COM, no polling, no `Sleep()`.
- **In-memory validation** — `module.json` is read directly from the ZIP archive before any files touch disk.
- **Path-traversal protection** — entries containing `..` or absolute paths are rejected.
- **Clean failure** — partially extracted directories are removed on error.

### Opening `.animod` Files From Windows

When Windows launches `Animura.exe "<path>.animod"` (Open With, default file
association, or a direct command line):

1. `CommandLine::parseArguments()` extracts the package path from argv,
   ignoring flags and handling spaces/quotes safely.
2. If another instance holds `Animura.lock`, the new process sends a
   newline-delimited JSON `{"action":"open","path":"..."}` frame over the
   existing `AnimuraInstance` `QLocalSocket` channel and exits. Legacy plain
   `show` frames remain supported.
3. The running (or newly started) instance validates that the path exists, is a
   file, and is readable, then calls `WallpaperController::installModuleFromPath()`
   — the same validation/extraction code used by the file dialog.
4. The window is shown, catalog changes are pushed as `modulesChanged`, and a
   `moduleInstallResult` message (`success`, `message`) is posted. Messages
   emitted before the React app is ready are queued by `WebView2Host` and
   flushed after the frontend sends `uiReady`, so success/error toasts are not
   lost when the app starts from a file association.

### File Association Registration

Registration is per-user under `HKCU`, so it needs no elevation and never
writes the protected `FileExts\.animod\UserChoice` key:

- `HKCU\Software\Classes\.animod`: default ProgID `Animura.ModulePackage`,
  `Content Type`, and `OpenWithProgids\Animura.ModulePackage`.
- `HKCU\Software\Classes\Animura.ModulePackage`: description, `DefaultIcon`
  (`"<Animura.exe>",-102`), and `shell\open\command` (`"<Animura.exe>" "%1"`).
- `HKCU\Software\Classes\Applications\Animura.exe`: `FriendlyAppName`,
  `SupportedTypes\.animod`, `DefaultIcon`, and `shell\open\command`.
- `HKCU\Software\Animura\Capabilities` + `HKCU\Software\RegisteredApplications`:
  exposes Animura in Default Apps / Open With.

The app ensures registration on normal launch for portable installs.
Installers/uninstallers can use:

- `Animura.exe --register-file-association`
- `Animura.exe --unregister-file-association`

`unregisterAssociation()` deletes values only when they still match what
Animura wrote, leaves third-party defaults/custom values/modified commands in
place, and removes only keys that become empty. `installer/Animura.iss` calls
the register flag during install and the unregister flag during uninstall.

### Windows Limitations
- Windows 10/11 protects `UserChoice`; Animura cannot and does not set itself
  as the default by writing that key. Users select Animura through **Open With**
  or **Settings → Default apps**. If another app already owns the legacy
  `.animod` association, Animura preserves it while still appearing in Open With.
- Registration is per-user (`HKCU`); other Windows accounts register on their
  own first launch/install.
- Explorer may cache file icons/associations until the shell notification runs
  or Explorer refreshes.

---

## Application Shutdown

```
QApplication::quit() triggered (tray menu)
  → QCoreApplication::aboutToQuit signal
  → WallpaperController::stopWallpaper()    // Stop any running module
  → ~WallpaperController()
     ├─ stopWallpaper() again (idempotent via m_running guard)
     └─ m_wallpaperBridge.reset()
  → ~WebView2Host()
     ├─ m_webViewController->Close(), Release()
     ├─ m_webView->Release()
     ├─ m_env->Release()
     └─ m_bridge->Release()
  → ~ModuleLibrary()
     └─ FreeLibrary(m_lib)                  // Unload module DLL
  → ~QApplication                          // Qt cleanup
```

---

## Frontend → C++ Communication Flow

```
1. React calls bridge function (e.g., bridge.getModulesList())
     → window.chrome.webview.hostObjects.nativeBridge.GetModulesList()

2. WebView2 COM proxy:
     → Calls NativeBridge::GetIDsOfNames("GetModulesList") → returns DISPID 1
     → Calls NativeBridge::Invoke(DISPID 1, ...)

3. NativeBridge::Invoke (on WebView2 thread):
     → QMetaObject::invokeMethod(m_controller, [&]() { ... },
         Qt::BlockingQueuedConnection)
     → Blocks WebView2 thread until main thread completes

4. WallpaperController (on Qt main thread):
     → Executes the requested method
     → If startWallpaper/stopWallpaper: emit runningModuleChanged()
     → Signal handler in main.cpp: PostWebMessageAsJson to JS

5. NativeBridge::Invoke returns result as BSTR:
     → WebView2 converts BSTR → JS string
     → JS bridge wrapper parses/coerces types (e.g., Number(result))

6. React state updates:
     → setRunningModuleId(), setModules(), etc.
     → Components re-render with new data
```

---

## Lifecycle Safety

| Phase | Why it's safe |
|---|---|
| Module creation | Runs on the worker thread — all rendering library init happens here |
| Module execution | `running` flag checked once per frame, atomic load |
| `m_module->stop()` | Called cross-thread — safe (atomic store) |
| `m_module->hwnd()` | Called cross-thread — safe (returns const pointer) |
| `m_worker.join()` | Blocks main thread until worker exits — correct synchronization |
| `m_module.reset()` | **Called inside worker lambda after `run()` returns** — same thread as creation |
| DLL unload | `FreeLibrary` happens after `m_module.reset()` — safe |
| Wallpaper restore | Win32 `SetWallpaper` — independent of module state |
| NativeBridge marshaling | Cross-thread with BQ connection — correct |

---

## Thread Lifecycle Rules

1. **Worker thread is the rendering thread.** All rendering library init, window creation, context management, rendering, and teardown happen here.
2. **Main thread never touches the render context.** The Qt main thread only calls `m_module->stop()` (atomic store) and `m_module->hwnd()` (read-only pointer return).
3. **`stop()` does not block.** It signals the worker thread to exit, then returns immediately.
4. **`join()` blocks the main thread** until the worker thread's `run()` returns.
5. **Module destruction happens on the worker thread** — the thread lambda calls `m_module.reset()` after `run()` returns, ensuring teardown on the same thread as creation.
6. **DLL unload must happen after module destruction** — `ModuleLibrary::unload()` correctly occurs after `m_module.reset()`.
7. **NativeBridge marshals to main thread** — WebView2 threads never touch C++ state directly.
