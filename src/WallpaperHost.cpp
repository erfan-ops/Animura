/**
 * @file WallpaperHost.cpp
 * @brief Implementation of the RAII-style wallpaper window attachment manager.
 *
 * Handles three platform-specific attachment paths: Windows 7 legacy,
 * ModernRaised (Windows 8+), and Classic. See the header for the full
 * interface documentation.
 *
 * @see WallpaperHost, DesktopHostInfo
 */

#include <WallpaperHost.hpp>
#include <Win32Utils.hpp>
#include <Logger.hpp>

#include <VersionHelpers.h>

namespace animura::desktop {

WallpaperHost::WallpaperHost(DesktopHostInfo info) : m_info(info) {}

WallpaperHost::~WallpaperHost() {
    if (m_attached && m_hwndWallpaper) {
        Detach();
    }
}

WallpaperHost::WallpaperHost(WallpaperHost&& other) noexcept
    : m_info(other.m_info),
      m_hwndWallpaper(other.m_hwndWallpaper),
      m_attached(other.m_attached) {
    other.m_hwndWallpaper = nullptr;
    other.m_attached = false;
}

WallpaperHost& WallpaperHost::operator=(WallpaperHost&& other) noexcept {
    if (this != &other) {
        if (m_attached && m_hwndWallpaper) {
            Detach();
        }
        m_info = other.m_info;
        m_hwndWallpaper = other.m_hwndWallpaper;
        m_attached = other.m_attached;
        other.m_hwndWallpaper = nullptr;
        other.m_attached = false;
    }
    return *this;
}

bool WallpaperHost::Attach(HWND hwndWallpaper) {
    if (!IsWindow(hwndWallpaper)) {
        LOG_ERROR("Attach: invalid window handle");
        return false;
    }
    if (!m_info.IsValid()) {
        LOG_ERROR("Attach: invalid desktop host info (no host or DefView)");
        return false;
    }
    if (m_attached) {
        LOG_WARNING("Attach: already attached");
        return false;
    }

    m_hwndWallpaper = hwndWallpaper;

    RECT prct;
    GetWindowRect(m_info.hwndHost, &prct);

    if (IsWindows7OrGreater() && !IsWindows8OrGreater()) {
        if (SetParent(hwndWallpaper, m_info.hwndProgman) == 0) {
            LOG_ERROR("Attach: SetParent failed (Win7 path), error " << GetLastError());
            m_hwndWallpaper = nullptr;
            return false;
        }
    }
    else {
        if (m_info.layout == DesktopLayout::ModernRaised) {
            win32::SanitizeWindowStyles(hwndWallpaper, true);
            // Adds WS_EX_LAYERED if required.
            // Note: Godot fails to apply WS_EX_LAYERED if attached after SetParent.
            win32::SetWindowTransparency(hwndWallpaper, 255);

            if (SetParent(hwndWallpaper, m_info.hwndProgman) == 0) {
                LOG_ERROR("Attach: SetParent failed (ModernRaised), error " << GetLastError());
                m_hwndWallpaper = nullptr;
                return false;
            }

            ShowWindow(hwndWallpaper, SW_SHOW);

            int windowFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;

            SetWindowPos(hwndWallpaper,
                m_info.hwndDefView,
                0,
                0,
                0,
                0,
                windowFlags);

            EnsureWorkerWZOrder();
        }
        else {
            if (SetParent(hwndWallpaper, m_info.hwndHost) == 0) {
                LOG_ERROR("Attach: SetParent failed, error " << GetLastError());
                m_hwndWallpaper = nullptr;
                return false;
            }
        }
    }

    if (!SetWindowPos(hwndWallpaper,
                      HWND_BOTTOM,
                      0,
                      0,
                      prct.right - prct.left,
                      prct.bottom - prct.top,
                      SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER))
    {
        LOG_ERROR("Attach: SetWindowPos failed, error " << GetLastError());
        SetParent(hwndWallpaper, nullptr);
        m_hwndWallpaper = nullptr;
        return false;
    }
    RefreshDesktop();

    m_attached = true;
    LOG_INFO("Wallpaper window attached to desktop host");
    return true;
}

void WallpaperHost::EnsureWorkerWZOrder() {
    if (m_info.layout != DesktopLayout::ModernRaised) {
        LOG_ERROR("Not modern raised why are we even seeing this???");
        return;
    }

    if (win32::GetLastChildWindow(m_info.hwndProgman) != m_info.hwndWorkerW) {
        LOG_ERROR("Unexpected WorkerW Z-order.");

        UINT windowFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;

        SetWindowPos(m_info.hwndWorkerW,
            HWND_BOTTOM,
            0,
            0,
            0,
            0,
            windowFlags);
    }
}

bool WallpaperHost::Detach() {
    if (!m_attached || !IsWindow(m_hwndWallpaper)) {
        m_attached = false;
        m_hwndWallpaper = nullptr;
        return true;
    }

    // Restore to top-level (desktop-owned) so the renderer can clean up normally.
    SetParent(m_hwndWallpaper, nullptr);

    // Restore popup styles so it can live independently again.
    win32::SanitizeWindowStyles(m_hwndWallpaper, false);

    // Push it to the bottom of the Z-order without activating.
    SetWindowPos(m_hwndWallpaper, HWND_BOTTOM, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    LOG_INFO("Wallpaper window detached from desktop host");
    m_attached = false;
    m_hwndWallpaper = nullptr;
    return true;
}

void WallpaperHost::RefreshDesktop() {
    // Otherwise will destroy the current WorkerW
    if (m_info.layout == DesktopLayout::ModernRaised)
        return;

    SystemParametersInfo(SPI_SETDESKWALLPAPER, 0, nullptr, SPIF_UPDATEINIFILE);
}

} // namespace animura::desktop