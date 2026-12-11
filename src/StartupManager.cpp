#pragma once

#include <Windows.h>
#include <string>

namespace StartupManager
{

constexpr const wchar_t* RUN_KEY =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

constexpr const wchar_t* APP_NAME = L"Animura";

bool enable() {
    wchar_t path[MAX_PATH];

    if (!GetModuleFileName(nullptr, path, MAX_PATH))
        return false;

    HKEY key = nullptr;

    if (RegOpenKeyEx(
            HKEY_CURRENT_USER,
            RUN_KEY,
            0,
            KEY_SET_VALUE,
            &key) != ERROR_SUCCESS)
        return false;

    std::wstring command = L"\"" + std::wstring(path) + L"\" --startup";

    const auto result = RegSetValueEx(
        key,
        APP_NAME,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()),
        static_cast<DWORD>(
            (command.size() + 1) * sizeof(wchar_t)
        )
    );

    RegCloseKey(key);

    return result == ERROR_SUCCESS;
}

bool disable() {
    HKEY key = nullptr;

    if (RegOpenKeyEx(
            HKEY_CURRENT_USER,
            RUN_KEY,
            0,
            KEY_SET_VALUE,
            &key) != ERROR_SUCCESS)
        return false;

    const auto result = RegDeleteValue(key, APP_NAME);

    RegCloseKey(key);

    return result == ERROR_SUCCESS ||
            result == ERROR_FILE_NOT_FOUND;
}

bool isEnabled() {
    HKEY key = nullptr;

    if (RegOpenKeyEx(
            HKEY_CURRENT_USER,
            RUN_KEY,
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS)
        return false;

    const auto result = RegQueryValueEx(
        key, APP_NAME, nullptr, nullptr, nullptr, nullptr
    );

    RegCloseKey(key);

    return result == ERROR_SUCCESS;
}

} // namespace StartupManager
