/**
 * @file Win32Utils.hpp
 * @brief Win32 window style, geometry, and transparency utility functions.
 *
 * These free functions provide common Win32 window manipulation patterns
 * used by the wallpaper host attachment logic. They operate on HWNDs and
 * have no rendering library dependency — they are pure Win32 API wrappers.
 *
 * All functions in this header live in the @ref animura::win32 namespace.
 */

#pragma once

#include <Windows.h>

namespace animura::win32 {

// ------------------------------------------------------------------
// Window style helpers
// ------------------------------------------------------------------

/**
 * @brief Retrieves the standard window style (GWL_STYLE) of a window.
 *
 * @param hwnd Valid window handle.
 * @return The window's style bits as a LONG_PTR.
 */
[[nodiscard]] LONG_PTR GetWindowStyle(HWND hwnd);

/**
 * @brief Retrieves the extended window style (GWL_EXSTYLE) of a window.
 *
 * @param hwnd Valid window handle.
 * @return The window's extended style bits as a LONG_PTR.
 */
[[nodiscard]] LONG_PTR GetWindowExStyle(HWND hwnd);

/**
 * @brief Checks whether a specific extended style flag is set on a window.
 *
 * @param hwnd  Valid window handle.
 * @param style The extended style bit(s) to test (e.g., WS_EX_LAYERED).
 * @return true if all bits in @p style are set.
 */
[[nodiscard]] bool HasExtendedStyle(HWND hwnd, LONG_PTR style);

/**
 * @brief Strips decorative window styles and enforces child/popup
 *        cleanliness.
 *
 * Removes all window chrome (WS_CAPTION, WS_THICKFRAME, WS_SYSMENU, etc.)
 * so the wallpaper looks seamless. Also adds WS_EX_NOACTIVATE and
 * WS_EX_TOOLWINDOW to prevent the window from appearing on the taskbar
 * or stealing focus.
 *
 * When @p makeChild is true, removes WS_POPUP and adds WS_CHILD so the
 * window can be parented to a host. When false, removes WS_CHILD and
 * restores WS_POPUP so the window can live independently.
 *
 * @param hwnd      Valid window handle.
 * @param makeChild true to convert to a child window; false to restore
 *                  to a popup.
 */
void SanitizeWindowStyles(HWND hwnd, bool makeChild);

// ------------------------------------------------------------------
// Display geometry
// ------------------------------------------------------------------

/**
 * @brief Holds the origin and dimensions of the virtual screen
 *        (all monitors combined).
 */
struct VirtualScreenGeometry {
    int x{0};       ///< Left edge of the virtual screen.
    int y{0};       ///< Top edge of the virtual screen.
    int width{0};   ///< Total width of the virtual screen.
    int height{0};  ///< Total height of the virtual screen.
};

/**
 * @brief Retrieves the virtual screen geometry via GetSystemMetrics.
 *
 * @return A VirtualScreenGeometry with the combined monitor bounds.
 */
[[nodiscard]] VirtualScreenGeometry GetVirtualScreenGeometry();

/**
 * @brief ORs a style flag onto the window's existing GWL_STYLE.
 *
 * Reads the current style, ORs in @p styleToAdd, and writes it back.
 *
 * @param hwnd       Valid window handle.
 * @param styleToAdd The style bit(s) to add (e.g., WS_CHILD).
 */
void AddWindowStyle(HWND hwnd, LONG_PTR styleToAdd);

/**
 * @brief Reparents a window, distinguishing success from failure correctly.
 *
 * `SetParent()` returns the *previous* parent window, which is NULL whenever
 * the window was previously top-level — so a NULL return on its own does not
 * mean the call failed. This wrapper clears the last error before calling and
 * treats a non-zero `GetLastError()` afterwards as the only failure signal.
 *
 * @param child  Window to reparent.
 * @param parent New parent window (Progman or a WorkerW), or nullptr to
 *               detach the window back to the desktop.
 * @return true if the reparent succeeded.
 */
[[nodiscard]] bool TrySetParent(HWND child, HWND parent);

/**
 * @brief Makes a window layered and sets its overall transparency.
 *
 * Adds WS_EX_LAYERED as an extended style if not already present, then
 * calls SetLayeredWindowAttributes with LWA_ALPHA.
 *
 * @param hwnd          Valid window handle.
 * @param transparency  Alpha value: 0 (fully transparent) to 255 (opaque).
 *                      Default is 255 (fully opaque).
 */
void SetWindowTransparency(HWND hwnd, BYTE transparency = 255);

/**
 * @brief Returns the last (Z-order bottommost) child window of a parent.
 *
 * Uses EnumChildWindows internally; the last child visited by the
 * enumeration is the bottommost in Z-order.
 *
 * @param parent Valid parent window handle.
 * @return The HWND of the last child, or nullptr if @p parent has no
 *         children.
 */
HWND GetLastChildWindow(HWND parent);

} // namespace animura::win32