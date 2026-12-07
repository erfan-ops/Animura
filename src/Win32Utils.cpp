/**
 * @file Win32Utils.cpp
 * @brief Implementation of Win32 window style, geometry, and transparency
 *        utility functions.
 *
 * @see animura::win32
 */

#include <Win32Utils.hpp>

#include <combaseapi.h>

namespace animura::win32 {

LONG_PTR GetWindowStyle(HWND hwnd) { return GetWindowLongPtrW(hwnd, GWL_STYLE); }
LONG_PTR GetWindowExStyle(HWND hwnd) { return GetWindowLongPtrW(hwnd, GWL_EXSTYLE); }

bool HasExtendedStyle(HWND hwnd, LONG_PTR style) {
    return hwnd && (GetWindowExStyle(hwnd) & style) != 0;
}

void SanitizeWindowStyles(HWND hwnd, bool makeChild) {
    LONG_PTR style = GetWindowStyle(hwnd);
    LONG_PTR exStyle = GetWindowExStyle(hwnd);

    // Remove all window chrome so the wallpaper looks seamless.
    constexpr LONG_PTR kStyleMask = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
                                    WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_BORDER |
                                    WS_DLGFRAME;
    style &= ~kStyleMask;

    if (makeChild) {
        style &= ~WS_POPUP;
        style |= WS_CHILD;
    } else {
        style &= ~WS_CHILD;
        style |= WS_POPUP;
    }

    // Prevent the window from stealing focus or appearing on the taskbar.
    exStyle |= WS_EX_NOACTIVATE;
    exStyle &= ~WS_EX_APPWINDOW;
    exStyle |= WS_EX_TOOLWINDOW; // Keep us off the taskbar

    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
}

VirtualScreenGeometry GetVirtualScreenGeometry() {
    return {
        GetSystemMetrics(SM_XVIRTUALSCREEN),
        GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN),
        GetSystemMetrics(SM_CYVIRTUALSCREEN)
    };
}

void AddWindowStyle (HWND hwnd, LONG_PTR styleToAdd) {
    LONG_PTR currentStyle = GetWindowLongPtr(hwnd, GWL_STYLE);
    LONG_PTR newStyle = currentStyle | styleToAdd;

    SetWindowLongPtr(hwnd, GWL_STYLE, newStyle);
}

bool TrySetParent(HWND child, HWND parent) {
    // A null parent is valid: it detaches the window back to the desktop.
    if (!child) return false;

    // SetParent returns the previous parent, which is NULL for a top-level window.
    // Clear the last error first so a NULL result is not mistaken for a failure.
    SetLastError(ERROR_SUCCESS);
    SetParent(child, parent);

    const DWORD error = GetLastError();
    if (error != ERROR_SUCCESS) {
        SetLastError(error); // Preserve it for the caller's logging.
        return false;
    }
    return true;
}

void SetWindowTransparency(HWND hwnd, BYTE transparency) {
    LONG_PTR exStyle = GetWindowExStyle(hwnd);
    if ((exStyle & WS_EX_LAYERED) == 0)
    {
        LONG_PTR styleNewWindowExtended = exStyle | WS_EX_LAYERED;
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, styleNewWindowExtended);
    }
    SetLayeredWindowAttributes(hwnd, 0, transparency, LWA_ALPHA);
}

HWND GetLastChildWindow(HWND parent) {
    HWND lastChild = NULL;
    
    EnumChildWindows(parent, [](HWND hWnd, LPARAM lParam) -> BOOL {
        HWND* lastChildPtr = reinterpret_cast<HWND*>(lParam);
        *lastChildPtr = hWnd;
        return TRUE; // Continue enumeration
    }, reinterpret_cast<LPARAM>(&lastChild));
    
    return lastChild;
}

} // namespace animura::win32