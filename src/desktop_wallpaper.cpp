/**
 * @file desktop_wallpaper.cpp
 * @brief Implementation of the IDesktopWallpaper COM wrapper with registry
 *        fallback for desktop wallpaper image save/restore.
 *
 * @see SystemWallpaperBridge
 */

#include <desktop_wallpaper.hpp>
#include <Logger.hpp>


namespace animura::desktop {


SystemWallpaperBridge::SystemWallpaperBridge() {
    InitializeCom();
}

SystemWallpaperBridge::~SystemWallpaperBridge() {
    if (comInitialized_) {
        desktopWallpaperHandle.Reset();
        CoUninitialize();
    }
}

void SystemWallpaperBridge::InitializeCom() {
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!SUCCEEDED(coHr)) {
        LOG_WARNING("Desktop wallpaper COM interface unavailable (0x"
                    << std::hex << coHr << std::dec
                    << "), using registry fallback");
        return;
    }

    HRESULT hr = CoCreateInstance(
        CLSID_DesktopWallpaper,
        nullptr,
        CLSCTX_ALL,
        IID_PPV_ARGS(&desktopWallpaperHandle)
    );

    comInitialized_ = SUCCEEDED(hr);

    if (comInitialized_) {
        LOG_INFO("Desktop wallpaper COM interface initialized");
    } else {
        LOG_WARNING("Desktop wallpaper COM interface unavailable (0x"
                    << std::hex << hr << std::dec
                    << "), using registry fallback");
    }
}

[[nodiscard]] std::wstring SystemWallpaperBridge::GetWallpaper() const {
    if (comInitialized_) {
        // Get Wallpaper Path from the IDesktopWallpaper COM interface
        LPWSTR wallpaperPath = nullptr;
        desktopWallpaperHandle->GetWallpaper(nullptr, &wallpaperPath);

        std::wstring results = wallpaperPath;

        CoTaskMemFree(wallpaperPath);

        return results;
    }
    else {
        // Get Wallpaper Path from the registry
        wchar_t buf[MAX_PATH] = {};
        if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, buf, 0)) {
            return std::wstring(buf);
        }
        return std::wstring();
    }
}

bool SystemWallpaperBridge::SetWallpaper(const std::wstring& path) const {
    if (comInitialized_) {
        // Set Wallpaper Path using the IDesktopWallpaper COM interface
        HRESULT hr = desktopWallpaperHandle->SetWallpaper(nullptr, path.c_str());
        return SUCCEEDED(hr);
    }
    else {
        // Set Wallpaper Path using the registry
        return SystemParametersInfo(
            SPI_SETDESKWALLPAPER,
            0,
            (PVOID)path.data(),
            SPIF_SENDCHANGE
        ) == TRUE;
    }
}

}