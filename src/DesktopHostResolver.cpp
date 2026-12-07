/**
 * @file DesktopHostResolver.cpp
 * @brief Implementation of the Windows shell window hierarchy probe.
 *
 * @see DesktopHostResolver, DesktopHostInfo, DesktopLayout
 */

#include <DesktopHostResolver.hpp>
#include <Win32Utils.hpp>
#include <Logger.hpp>

#include <VersionHelpers.h>

namespace animura::desktop {

// Undocumented message to trigger shell worker (WorkerW) creation.
constexpr UINT kShellWorkerMessage = 0x052C;

DesktopHostResolver::DesktopHostResolver()
: isWin7(IsWindows7OrGreater() && !IsWindows8OrGreater())
{}

// ------------------------------------------------------------------
// Public API
// ------------------------------------------------------------------
DesktopHostInfo DesktopHostResolver::Resolve() {
    DesktopHostInfo info{};
    info.hwndProgman = FindWindowW(L"Progman", nullptr);
    if (!info.hwndProgman) {
        LOG_WARNING("Desktop host resolution failed: Progman window not found");
        return info;
    }

    // Step 0: Determine which desktop flavour the shell is using *before* poking
    // it. The raised desktop is a property of Progman itself (it has no GDI
    // surface at all), while the 0x052C message below can move SHELLDLL_DefView
    // out of Progman — i.e. it can change the very hierarchy we would otherwise
    // classify by.
    const bool isRaisedDesktop =
        win32::HasExtendedStyle(info.hwndProgman, WS_EX_NOREDIRECTIONBITMAP);

    // Step 1: Force the shell to initialize the desktop worker infrastructure.
    // This is required on classic layouts where WorkerW may not exist until
    // we poke Progman. On modern layouts this is effectively a no-op but harmless.
    EnsureShellWorkerInitialized(info.hwndProgman);

    // Step 2: Locate SHELLDLL_DefView and its immediate parent.
    // We enumerate top-level windows because DefView may live under Progman
    // (raised) or under a top-level WorkerW (classic).
    auto result = FindDefViewAndParent();

    // Fallback: the icons may be a direct child of Progman even though the
    // enumeration above did not see them (transient shell state).
    if (!result.defView) {
        LOG_INFO("SHELLDLL_DefView not found via enumeration, attempting direct search");
        result.defView = FindWindowExW(info.hwndProgman, nullptr, L"SHELLDLL_DefView", nullptr);
        if (result.defView) {
            result.parent = info.hwndProgman;
        }
    }

    if (!result.defView) {
        LOG_WARNING("Desktop host resolution failed: SHELLDLL_DefView not found");
        return info;
    }

    info.hwndDefView = result.defView;

    // Step 3: Classify the layout and pick the window to parent to.
    //
    // - Raised desktop (Progman has WS_EX_NOREDIRECTIONBITMAP): Progman owns both
    //   SHELLDLL_DefView and a child WorkerW. The WorkerW is the shell's actual
    //   wallpaper surface: hardware-rendered (OpenGL/D3D) module windows are not
    //   presented when parented directly to Progman, but they are presented when
    //   parented to this WorkerW. Fall back to Progman only when no WorkerW can
    //   be found.
    // - Classic desktop: SHELLDLL_DefView lives in a top-level WorkerW and the
    //   wallpaper surface is the next WorkerW below it in Z-order. That WorkerW
    //   is the window to parent to.
    if (ClassifyLayout(info.hwndProgman, result.parent, isRaisedDesktop) ==
        DesktopLayout::ModernRaised) {
        info.layout = DesktopLayout::ModernRaised;

        // The shell creates/reveals the WorkerW in response to the 0x052C
        // message above, but creation is not guaranteed to be synchronous.
        // Wait briefly before deciding to fall back to the Progman path.
        for (int attempt = 0; attempt < 10 && !info.hwndWorkerW; ++attempt) {
            info.hwndWorkerW = FindWindowExW(info.hwndProgman, nullptr,
                                             L"WorkerW", nullptr);
            if (!info.hwndWorkerW && attempt + 1 < 10)
                Sleep(50);
        }

        if (info.hwndWorkerW) {
            info.hwndHost = info.hwndWorkerW;
        } else {
            // A layered child of Progman still works for GDI modules and keeps
            // the desktop usable, even though GL/D3D surfaces may not appear.
            LOG_WARNING("Raised desktop: no WorkerW child of Progman yet; "
                        "falling back to a layered child of Progman");
            info.hwndHost = info.hwndProgman;
        }
    } else {
        info.layout = DesktopLayout::Classic;
        info.hwndWorkerW = FindWindowExW(nullptr, result.parent, L"WorkerW", nullptr);
        if (!info.hwndWorkerW) {
            // Some Windows 11 builds keep the WorkerW under Progman instead.
            info.hwndWorkerW = FindWindowExW(info.hwndProgman, nullptr, L"WorkerW", nullptr);
            if (info.hwndWorkerW) {
                LOG_INFO("Classic desktop: found the wallpaper WorkerW as a child of Progman");
            }
        }

        if (info.hwndWorkerW) {
            info.hwndHost = info.hwndWorkerW;
        } else {
            // Nothing left to sit inside; the only remaining layer is Progman,
            // which needs the layered treatment. Never fail for a missing WorkerW.
            LOG_WARNING("Classic desktop: no wallpaper WorkerW found; "
                        "falling back to a layered child of Progman");
            info.layout = DesktopLayout::ModernRaised;
            info.hwndHost = info.hwndProgman;
        }
    }

    LOG_DEBUG("Desktop layout classified: "
              << (info.layout == DesktopLayout::Classic ? "Classic" :
                  info.layout == DesktopLayout::ModernRaised ? "ModernRaised" : "Unknown"));

    if (isWin7) {
        // Windows 7: the shell has no separate wallpaper surface, so hide the
        // WorkerW and use Progman directly (plain SetParent, no layering).
        LOG_INFO("using Windows 7");
        if (info.hwndWorkerW && info.hwndWorkerW != info.hwndProgman)
            ShowWindow(info.hwndWorkerW, SW_HIDE);

        info.hwndHost = info.hwndProgman;
        info.layout = DesktopLayout::Classic;
    }

    if (info.IsValid()) {
        LOG_INFO("Desktop host resolved successfully (layout: "
                 << (info.layout == DesktopLayout::Classic ? "Classic" : "ModernRaised")
                 << ", host: " << info.hwndHost
                 << ", defView: " << info.hwndDefView
                 << ", workerW: " << info.hwndWorkerW << ")");
    } else {
        LOG_WARNING("Desktop host resolution: no valid host window found for layout");
    }

    return info;
}

// ------------------------------------------------------------------
// Step 1: Trigger shell worker creation
// ------------------------------------------------------------------
void DesktopHostResolver::EnsureShellWorkerInitialized(HWND hwndProgman) {
    // Ask Progman to create (or reveal) the WorkerW that renders the wallpaper.
    // Only (wParam 0xD, lParam 0x1) is the command the shell recognises; other
    // combinations are not, so a single send is both sufficient and correct.
    //
    // The return value is the *message result*, and Progman answers this message
    // with 0, so a zero return on its own says nothing about success. Clear the
    // last error first and only report a real failure/timeout.
    DWORD_PTR lpdwResult = 0;
    SetLastError(ERROR_SUCCESS);

    const LRESULT result = SendMessageTimeoutW(hwndProgman, kShellWorkerMessage,
                                               0xD, 1, SMTO_NORMAL, 1000, &lpdwResult);
    if (result == 0 && GetLastError() != ERROR_SUCCESS) {
        LOG_WARNING("Shell worker message (0x052C) failed or timed out, error " << GetLastError());
    }
}

// ------------------------------------------------------------------
// Step 2: Parent-of-SHELLDLL_DefView lookup
// ------------------------------------------------------------------
DesktopHostResolver::DefViewSearchResult
DesktopHostResolver::FindDefViewAndParent() {
    DefViewSearchResult result{};

    EnumWindows(
        [](HWND hwndTopLevel, LPARAM lParam) -> BOOL {
            auto* out = reinterpret_cast<DefViewSearchResult*>(lParam);

            // Is SHELLDLL_DefView an immediate child of this top-level window?
            HWND child = FindWindowExW(hwndTopLevel, nullptr,
                                       L"SHELLDLL_DefView", nullptr);
            if (child) {
                out->defView = child;
                out->parent = hwndTopLevel;
                return FALSE; // Stop: we found the desktop's DefView.
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));

    return result;
}

// ------------------------------------------------------------------
// Step 3: Classify layout based on Progman styles & parent identity
// ------------------------------------------------------------------
DesktopLayout DesktopHostResolver::ClassifyLayout(HWND hwndProgman,
                                                  HWND hwndParent,
                                                  bool isRaisedDesktop) {
    // The authoritative signal: on a raised desktop Progman has no GDI surface
    // at all and the shell composites the wallpaper itself. The module window
    // therefore needs the raised treatment (layered, under the shell WorkerW
    // when present). This flag is sampled *before* the 0x052C poke, which can
    // move SHELLDLL_DefView and change the hierarchy below.
    if (isRaisedDesktop || win32::HasExtendedStyle(hwndProgman, WS_EX_NOREDIRECTIONBITMAP)) {
        return DesktopLayout::ModernRaised;
    }

    if (hwndParent == hwndProgman) {
        // DefView lives directly under Progman (un-raised desktop, and Windows 7).
        // Treat it as raised so the window ends up below the icons.
        return DesktopLayout::ModernRaised;
    }

    // DefView lives under a top-level WorkerW. This is the classic layout where
    // the shell exposes a separate wallpaper surface as its next sibling.
    return DesktopLayout::Classic;
}

} // namespace animura::desktop
