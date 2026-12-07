/**
 * @file DesktopHostResolver.hpp
 * @brief Desktop shell host resolution — finds the correct window to parent
 *        a wallpaper module to.
 *
 * Windows places wallpaper behind desktop icons using either a top-level
 * WorkerW window (Classic layout) or a SHELLDLL_DefView child of Progman
 * with a sibling WorkerW (ModernRaised layout, Windows 8+). This module
 * probes the shell window hierarchy to determine which variant is active
 * and returns the HWNDs needed for wallpaper attachment.
 *
 * @see WallpaperHost for the RAII attachment wrapper that consumes the
 *      resolved DesktopHostInfo.
 * @see SystemWallpaperBridge for wallpaper image save/restore (separate
 *      concern from host window resolution).
 */

#pragma once

#include <Windows.h>

namespace animura::desktop {

// ------------------------------------------------------------------
// Desktop shell layout variants
// ------------------------------------------------------------------

/**
 * @brief Identifies the shell window layout used to host the desktop
 *        wallpaper on this system.
 *
 * The two variants reflect different Windows shell architectures:
 * - **Classic**: A top-level WorkerW owns SHELLDLL_DefView. The module
 *   window is parented directly to that WorkerW.
 * - **ModernRaised**: Progman owns SHELLDLL_DefView, and a child WorkerW
 *   provides the wallpaper surface behind it. The module window is
 *   parented to that WorkerW; when it is unavailable, a layered child of
 *   Progman is used as a fallback. This is the default on Windows 8+.
 */
enum class DesktopLayout {
    Classic,           ///< WorkerW (top-level) owns SHELLDLL_DefView.
    ModernRaised       ///< Progman owns SHELLDLL_DefView + WorkerW sibling.
};

// ------------------------------------------------------------------
// Resolved host-window handles
// ------------------------------------------------------------------

/**
 * @brief The set of shell window handles needed to attach a wallpaper
 *        module to the desktop.
 *
 * All fields are populated by DesktopHostResolver::Resolve(). Call
 * IsValid() before use — an invalid result means resolution failed
 * and wallpaper attachment is not possible.
 *
 * @note The struct fields are public for easy access, but should be
 *       treated as read-only by consumers. Only DesktopHostResolver
 *       should construct instances.
 */
struct DesktopHostInfo {
    /**
     * @brief The window to call SetParent() on.
     *
     * - **ModernRaised**: the shell's WorkerW wallpaper surface when it
     *   exists. Hardware-rendered windows are not presented when parented
     *   directly to Progman on this layout. If no WorkerW exists, this is
     *   `hwndProgman` and the window is a layered child below DefView.
     * - **Classic**: the WorkerW that sits below the icon layer.
     * - **Windows 7**: `hwndProgman`.
     *
     * Falls back to `hwndProgman` whenever no WorkerW could be found, so a
     * missing WorkerW never prevents attachment.
     */
    HWND hwndHost{nullptr};
    HWND hwndDefView{nullptr};   ///< SHELLDLL_DefView handle (icon container).
    /**
     * @brief WorkerW handle, when one exists.
     *
     * On a raised desktop this is the shell's wallpaper surface *inside*
     * Progman and is the preferred parent for module windows. It may
     * legitimately be null — the shell creates it asynchronously — which
     * must not block attachment.
     */
    HWND hwndWorkerW{nullptr};
    HWND hwndProgman{nullptr};   ///< Progman handle (desktop root window).
    DesktopLayout layout{DesktopLayout::Classic};  ///< Detected shell layout.

    /**
     * @brief Returns true if the resolved info contains the minimum
     *        handles required for wallpaper attachment.
     *
     * Both hwndHost and hwndDefView must be non-null. hwndWorkerW is
     * deliberately not required because the resolver falls back to Progman.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        return hwndHost != nullptr && hwndDefView != nullptr;
    }
};

// ------------------------------------------------------------------
// Host resolution
// ------------------------------------------------------------------

/**
 * @brief Probes the Windows shell window hierarchy to find the correct
 *        wallpaper host window and layout.
 *
 * Resolution follows a three-step process:
 * 1. **EnsureShellWorkerInitialized**: Sends the undocumented
 *    `0x052C` message to Progman with `wParam=0xD, lParam=1` to reveal
 *    the shell worker (referenced from Lively Wallpaper).
 * 2. **FindDefViewAndParent**: Enumerates top-level windows to locate
 *    SHELLDLL_DefView and its parent.
 * 3. **ClassifyLayout**: Inspects Progman's extended styles and
 *    child hierarchy to determine Classic vs ModernRaised.
 *
 * On failure (e.g., Explorer not running), Resolve() returns a
 * DesktopHostInfo where IsValid() is false.
 *
 * @note This class performs pure Win32 window enumeration — no
 *       rendering library dependency. It can be called from any
 *       thread, though it is typically used from the main thread.
 *       The constructor detects the OS version (Win7 flag) which
 *       affects the attachment path in WallpaperHost.
 *
 * @see WallpaperHost
 */
class DesktopHostResolver {
public:
    /** @brief Constructs the resolver and caches the OS version. */
    DesktopHostResolver();

    ~DesktopHostResolver() = default;

    DesktopHostResolver(const DesktopHostResolver&) = delete;
    DesktopHostResolver& operator=(const DesktopHostResolver&) = delete;
    DesktopHostResolver(DesktopHostResolver&&) noexcept = default;
    DesktopHostResolver& operator=(DesktopHostResolver&&) noexcept = default;

    /**
     * @brief Resolves the desktop wallpaper host window.
     *
     * @return A DesktopHostInfo with all handles populated.
     *         Check IsValid() before using the result.
     */
    [[nodiscard]] DesktopHostInfo Resolve();

private:
    /**
     * @brief Sends the undocumented shell-worker message (0x052C) to
     *        Progman to ensure a WorkerW window is present.
     *
     * The shell only recognises wParam=0xD, lParam=1 for this purpose.
     * A zero message result is normal; a real failure is reported through
     * GetLastError()/timeout.
     *
     * @param hwndProgman Handle to the Progman window.
     */
    void EnsureShellWorkerInitialized(HWND hwndProgman);

    /** @brief Internal result from FindDefViewAndParent(). */
    struct DefViewSearchResult {
        HWND defView{nullptr};   ///< The SHELLDLL_DefView window.
        HWND parent{nullptr};    ///< Its immediate parent.
    };

    /**
     * @brief Enumerates all top-level windows to find SHELLDLL_DefView
     *        and its parent.
     *
     * @return A DefViewSearchResult. Both fields are null if DefView
     *         is not found.
     */
    [[nodiscard]] DefViewSearchResult FindDefViewAndParent();

    /**
     * @brief Classifies the shell layout by inspecting Progman's
     *        extended styles and child window hierarchy.
     *
     * The layout is ModernRaised when Progman carries
     * `WS_EX_NOREDIRECTIONBITMAP` (the "raised desktop with layered
     * ShellView") or when SHELLDLL_DefView is a direct child of Progman.
     * Otherwise it is Classic, where a top-level WorkerW owns DefView and
     * the wallpaper surface is its next sibling in Z-order.
     *
     * @param hwndProgman      Handle to Progman.
     * @param hwndParent       The parent window of SHELLDLL_DefView.
     * @param isRaisedDesktop  Whether Progman had
     *                         `WS_EX_NOREDIRECTIONBITMAP` when sampled
     *                         *before* the shell worker message was sent.
     * @return The detected DesktopLayout.
     */
    [[nodiscard]] DesktopLayout ClassifyLayout(HWND hwndProgman,
                                               HWND hwndParent,
                                               bool isRaisedDesktop);

    /** @brief True if running on Windows 7 (affects SetParent path). */
    bool isWin7{false};
};

} // namespace animura::desktop
