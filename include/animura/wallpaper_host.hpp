/**
 * @file wallpaper_host.hpp
 * @brief RAII-style wrapper that manages the lifecycle of a wallpaper window
 *        attached to a desktop shell host.
 *
 * WallpaperHost consumes a DesktopHostInfo (resolved by DesktopHostResolver)
 * and provides Attach() / Detach() to parent/un-parent a module HWND to the
 * correct shell window. The destructor automatically detaches if still
 * attached, ensuring the desktop is left in a clean state.
 *
 * The attachment logic handles three platform-specific paths:
 * - Windows 7 (legacy SetParent to Progman)
 * - ModernRaised (SetParent to Progman, Z-order below DefView)
 * - Classic (SetParent directly to the WorkerW host)
 *
 * @note Despite RAII-style cleanup in the destructor, the resource (wallpaper
 *       HWND) is acquired via a separate Attach() call, not at construction.
 *       This is a manager object, not strict RAII.
 * @see DesktopHostResolver, DesktopHostInfo
 */

#pragma once

#include <desktop_host_resolver.hpp>

namespace animura::desktop {

/**
 * @brief Manages the attach/detach lifecycle of a wallpaper module window
 *        on the Windows desktop.
 *
 * Usage:
 * 1. Construct with a resolved DesktopHostInfo.
 * 2. Call Attach(hwnd) to parent the module window to the desktop host.
 * 3. Call Detach() to restore the window to a standalone state, or let
 *    the destructor handle it automatically.
 *
 * Move-only: copying is deleted. Moving transfers ownership of the
 * attachment state; the source object is left in a detached state.
 */
class WallpaperHost {
public:
    /**
     * @brief Constructs a WallpaperHost with pre-resolved shell window
     *        handles.
     *
     * The host info is typically obtained from DesktopHostResolver::Resolve().
     *
     * @param info Resolved desktop shell window handles.
     */
    explicit WallpaperHost(DesktopHostInfo info);

    /**
     * @brief Detaches the wallpaper window if still attached, then
     *        destroys the host object.
     */
    ~WallpaperHost();

    WallpaperHost(const WallpaperHost&) = delete;
    WallpaperHost& operator=(const WallpaperHost&) = delete;

    /**
     * @brief Move constructor. Transfers attachment ownership.
     *
     * The source object is left with no HWND and in a detached state.
     */
    WallpaperHost(WallpaperHost&& other) noexcept;

    /**
     * @brief Move assignment. Detaches any currently attached window
     *        before taking ownership of the source's attachment.
     */
    WallpaperHost& operator=(WallpaperHost&& other) noexcept;

    /**
     * @brief Attaches a wallpaper module window to the resolved desktop
     *        host.
     *
     * The window is reparented, resized to cover the host, and pushed to
     * the bottom of the Z-order so it sits behind desktop icons.
     *
     * On Windows 7, the window is parented directly to Progman.
     * On Windows 8+ with ModernRaised layout, the window is parented to
     * Progman and Z-ordered below SHELLDLL_DefView with transparency
     * applied.
     * On Windows 8+ with Classic layout, the window is parented to the
     * WorkerW host window.
     *
     * @param hwndWallpaper Valid HWND of the module's render window.
     *        Must be a top-level window (will be reparented).
     * @return true if the window was successfully attached.
     */
    bool Attach(HWND hwndWallpaper);

    /**
     * @brief Detaches the wallpaper window and restores it to a
     *        standalone top-level window.
     *
     * Restores popup window styles (WS_POPUP) and pushes the window to
     * the bottom of the Z-order. Safe to call when not attached (no-op).
     *
     * @return true if detachment succeeded or was already detached.
     */
    bool Detach();

    /**
     * @brief Ensures the WorkerW window is at the bottom of the Z-order
     *        under Progman (ModernRaised layout only).
     *
     * No-op for Classic layout. Called automatically by Attach().
     */
    void EnsureWorkerWZOrder();

    /**
     * @brief Refreshes the desktop wallpaper display.
     *
     * For Classic layout, calls SystemParametersInfo(SPI_SETDESKWALLPAPER)
     * to force a desktop refresh. For ModernRaised layout, this is a
     * no-op (WorkerW is managed by the shell automatically).
     *
     * Called automatically by Attach().
     */
    void RefreshDesktop();

private:
    DesktopHostInfo m_info;          ///< Resolved shell window handles.
    HWND m_hwndWallpaper{nullptr};   ///< The attached wallpaper window, or null.
    bool m_attached{false};          ///< Whether Attach() completed successfully.
};

} // namespace animura::desktop