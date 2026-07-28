/**
 * @file desktop_wallpaper.hpp
 * @brief Thin wrapper around the Windows IDesktopWallpaper COM interface
 *        with a registry-based fallback for wallpaper image save/restore.
 *
 * SystemWallpaperBridge provides GetWallpaper() and SetWallpaper() for
 * saving the current desktop wallpaper image before a module starts and
 * restoring it after the module stops. On Windows 8+ it uses the COM
 * IDesktopWallpaper interface; on older systems it falls back to the
 * registry (SystemParametersInfo SPI_GETDESKWALLPAPER / SPI_SETDESKWALLPAPER).
 *
 * This class is intentionally separate from the host-resolution and
 * window-attachment machinery (DesktopHostResolver / WallpaperHost).
 *
 * @see DesktopHostResolver, WallpaperHost
 */

#pragma once

#include <string>

#include <Windows.h>
#include <shobjidl.h>
#include <wrl/client.h>


namespace animura::desktop {

/**
 * @brief Saves and restores the Windows desktop wallpaper image.
 *
 * On construction, initializes COM and creates an IDesktopWallpaper
 * interface pointer (requires Windows 8+). If COM initialization or
 * interface creation fails, the object silently falls back to the
 * registry-based SPI_*DESKWALLPAPER path.
 *
 * Usage:
 * - Call GetWallpaper() to save the current wallpaper path before
 *   starting a module.
 * - Call SetWallpaper() to restore the saved path after stopping.
 *
 * @note The window this class displays behind is the static desktop
 *       wallpaper image — it is NOT related to the live wallpaper
 *       module window or the WorkerW host window.
 */
class SystemWallpaperBridge {
public:
    /** @brief Initializes COM and creates the IDesktopWallpaper interface. */
    SystemWallpaperBridge();

    /** @brief Releases the COM interface and calls CoUninitialize(). */
    ~SystemWallpaperBridge();

    SystemWallpaperBridge(const SystemWallpaperBridge&) = delete;
    SystemWallpaperBridge& operator=(const SystemWallpaperBridge&) = delete;

    /**
     * @brief Sets the desktop wallpaper to the image at the given path.
     *
     * Uses IDesktopWallpaper::SetWallpaper on Windows 8+, or
     * SystemParametersInfo(SPI_SETDESKWALLPAPER) as a fallback.
     *
     * @param path Full path to the wallpaper image file.
     * @return true if the wallpaper was set successfully.
     */
    bool SetWallpaper(const std::wstring& path) const;

    /**
     * @brief Retrieves the current desktop wallpaper image path.
     *
     * Uses IDesktopWallpaper::GetWallpaper for the default monitor on
     * Windows 8+, or reads the registry (SPI_GETDESKWALLPAPER) as a
     * fallback.
     *
     * @return The wallpaper image path, or an empty string on failure.
     */
    [[nodiscard]] std::wstring GetWallpaper() const;

private:
    /**
     * @brief Initializes COM with COINIT_APARTMENTTHREADED and creates
     *        the IDesktopWallpaper COM interface.
     *
     * Failures are logged but not surfaced — the public methods fall
     * back to registry-based access.
     */
    void InitializeCom();

    /** COM interface pointer for IDesktopWallpaper (Windows 8+). */
    Microsoft::WRL::ComPtr<IDesktopWallpaper> desktopWallpaperHandle;

    /** Whether COM was successfully initialized (CoInitializeEx returned S_OK
     *  or S_FALSE). Drives the CoUninitialize() call in the destructor. */
    bool comInitialized_{false};
};

} // namespace animura::desktop