/**
 * @file WallpaperHost.cpp
 * @brief Implementation of the RAII-style wallpaper window attachment manager.
 *
 * Handles the two layout-specific attachment paths — ModernRaised (layered
 * child of the shell's WorkerW wallpaper surface, with a layered Progman
 * fallback) and Classic (child of the wallpaper WorkerW). The Windows 7 legacy
 * behaviour is decided in DesktopHostResolver and arrives here as a Classic
 * layout pointing at Progman. See the header for the full interface
 * documentation.
 *
 * @see WallpaperHost, DesktopHostInfo
 */

#include <WallpaperHost.hpp>
#include <Win32Utils.hpp>
#include <Logger.hpp>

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

    // The shell can replace its windows between Resolve() and Attach()
    // (explorer restart, the desktop being raised/un-raised, a display change).
    // Re-resolve when any handle we cached is no longer a window, instead of
    // parenting to a dead HWND.
    const bool staleHost =
        !IsWindow(m_info.hwndProgman) ||
        !IsWindow(m_info.hwndDefView) ||
        (m_info.hwndWorkerW && !IsWindow(m_info.hwndWorkerW)) ||
        !IsWindow(m_info.hwndHost);
    if (staleHost) {
        LOG_WARNING("Attach: cached desktop handles are stale, re-resolving");
        DesktopHostResolver resolver;
        m_info = resolver.Resolve();
        if (!m_info.IsValid()) {
            LOG_ERROR("Attach: desktop host could not be re-resolved");
            return false;
        }
    }

    m_hwndWallpaper = hwndWallpaper;

    const bool isRaised = m_info.layout == DesktopLayout::ModernRaised;
    const bool progmanHost = isRaised && m_info.hwndHost == m_info.hwndProgman;

    if (isRaised) {
        // Raised desktops need a layered child so DWM composites the renderer's
        // surface. Apply this *before* SetParent: changing WS_EX_LAYERED after
        // reparenting does not reliably take effect for hardware renderers.
        win32::SanitizeWindowStyles(hwndWallpaper, true);
        win32::SetWindowTransparency(hwndWallpaper, 255);
    }

    if (!win32::TrySetParent(hwndWallpaper, m_info.hwndHost)) {
        LOG_ERROR("Attach: SetParent failed ("
                  << (isRaised ? "ModernRaised" : "Classic")
                  << "), error " << GetLastError());
        m_hwndWallpaper = nullptr;
        return false;
    }

    if (isRaised) {
        ShowWindow(hwndWallpaper, SW_SHOW);
    }

    if (progmanHost) {
        // No WorkerW was available: our window is a sibling of SHELLDLL_DefView.
        // Insert it directly below the icon layer so it remains behind icons.
        SetWindowPos(hwndWallpaper,
            m_info.hwndDefView,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        EnsureWorkerWZOrder();
    }

    // Cover the host's client area. The position is parent-relative and all
    // hosts span the virtual screen, so (0,0) is the virtual-screen origin.
    // The Z-order is deliberately left alone here.
    RECT hostRect{};
    GetWindowRect(m_info.hwndHost, &hostRect);

    if (!SetWindowPos(hwndWallpaper,
                      nullptr,
                      0,
                      0,
                      hostRect.right - hostRect.left,
                      hostRect.bottom - hostRect.top,
                      SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER))
    {
        LOG_ERROR("Attach: SetWindowPos failed, error " << GetLastError());
        (void)win32::TrySetParent(hwndWallpaper, nullptr);
        m_hwndWallpaper = nullptr;
        return false;
    }

    if (isRaised) {
        // After a GL/D3D window is reparented and restyled, its presentation
        // surface can remain stale until the window receives a size change.
        // GLFW in particular will not present again when the new host has the
        // same dimensions as the window's creation size. Nudge the size by one
        // pixel and restore it so the renderer recreates / re-binds its surface.
        const int width  = hostRect.right - hostRect.left;
        const int height = hostRect.bottom - hostRect.top;
        if (width > 1 && height > 1) {
            SetWindowPos(hwndWallpaper, nullptr, 0, 0, width - 1, height,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                             SWP_FRAMECHANGED);
            Sleep(50);
            SetWindowPos(hwndWallpaper, nullptr, 0, 0, width, height,
                         SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                             SWP_FRAMECHANGED);
            Sleep(50);
        }
    }

    RefreshDesktop();

    m_attached = true;
    LOG_INFO("Wallpaper window attached to desktop host");
    return true;
}

void WallpaperHost::EnsureWorkerWZOrder() {
    if (m_info.layout != DesktopLayout::ModernRaised ||
        m_info.hwndHost != m_info.hwndProgman) {
        LOG_DEBUG("EnsureWorkerWZOrder: only applicable to the raised "
                  "Progman-fallback layout");
        return;
    }

    // The WorkerW is optional — the shell may not have created it yet.
    if (!m_info.hwndWorkerW || !IsWindow(m_info.hwndWorkerW) ||
        !m_info.hwndProgman || !IsWindow(m_info.hwndProgman)) {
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
