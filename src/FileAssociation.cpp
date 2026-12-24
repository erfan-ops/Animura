/**
 * @file FileAssociation.cpp
 * @brief Per-user Windows registry registration for Animura `.animod` packages.
 *
 * Registry layout written under HKEY_CURRENT_USER:
 *
 * - Software\Classes\.animod
 *     (Default)      = Animura.ModulePackage (only if unset or already ours)
 *     Content Type   = application/x-animura-module
 *     OpenWithProgids\Animura.ModulePackage = <marker>
 * - Software\Classes\Animura.ModulePackage
 *     (Default)      = Animura Wallpaper Module Package
 *     DefaultIcon    = "<Animura.exe>",-102
 *     shell\open\command = "<Animura.exe>" "%1"
 * - Software\Classes\Applications\Animura.exe
 *     FriendlyAppName = Animura
 *     DefaultIcon     = "<Animura.exe>",-102
 *     SupportedTypes\.animod = <marker>
 *     shell\open\command = "<Animura.exe>" "%1"
 * - Software\Animura\Capabilities
 *     ApplicationName / ApplicationDescription / ApplicationIcon
 *     FileAssociations\.animod = Animura.ModulePackage
 * - Software\RegisteredApplications
 *     Animura = Software\Animura\Capabilities
 *
 * The protected Explorer FileExts\.animod\UserChoice key is intentionally
 * never modified. Unregistration compares values before removing them so
 * user or third-party changes are preserved.
 */

#include <FileAssociation.hpp>

#include <Windows.h>
#include <ShlObj.h>

#include <algorithm>
#include <cwchar>
#include <initializer_list>
#include <vector>

namespace animura::file_association {

namespace {

constexpr wchar_t kExtensionKey[] =
    L"Software\\Classes\\.animod";
constexpr wchar_t kOpenWithProgIdsKey[] =
    L"Software\\Classes\\.animod\\OpenWithProgids";
constexpr wchar_t kProgIdKey[] =
    L"Software\\Classes\\Animura.ModulePackage";
constexpr wchar_t kProgIdIconKey[] =
    L"Software\\Classes\\Animura.ModulePackage\\DefaultIcon";
constexpr wchar_t kProgIdCommandKey[] =
    L"Software\\Classes\\Animura.ModulePackage\\shell\\open\\command";
constexpr wchar_t kApplicationKey[] =
    L"Software\\Classes\\Applications\\Animura.exe";
constexpr wchar_t kApplicationIconKey[] =
    L"Software\\Classes\\Applications\\Animura.exe\\DefaultIcon";
constexpr wchar_t kApplicationTypesKey[] =
    L"Software\\Classes\\Applications\\Animura.exe\\SupportedTypes";
constexpr wchar_t kApplicationCommandKey[] =
    L"Software\\Classes\\Applications\\Animura.exe\\shell\\open\\command";
constexpr wchar_t kCapabilitiesKey[] =
    L"Software\\Animura\\Capabilities";
constexpr wchar_t kFileAssociationsKey[] =
    L"Software\\Animura\\Capabilities\\FileAssociations";
constexpr wchar_t kRegisteredApplicationsKey[] =
    L"Software\\RegisteredApplications";
constexpr wchar_t kCapabilitiesRegistrationValue[] =
    L"Software\\Animura\\Capabilities";
constexpr wchar_t kApplicationDescription[] =
    L"Animura Wallpaper Engine";

void setError(std::wstring* error, const std::wstring& message) {
    if (error && error->empty()) {
        *error = message;
    }
}

std::wstring registryFailure(const std::wstring& operation,
                             const std::wstring& key,
                             LSTATUS status) {
    return operation + L" registry key \"" + key
        + L"\" failed (error " + std::to_wstring(status) + L").";
}

std::wstring stripSurroundingQuotes(std::wstring value) {
    auto isSpace = [](wchar_t ch) {
        return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
    };

    while (!value.empty() && isSpace(value.front())) {
        value.erase(value.begin());
    }
    while (!value.empty() && isSpace(value.back())) {
        value.pop_back();
    }
    if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

bool writeStringValue(HKEY root,
                      const std::wstring& keyPath,
                      const std::wstring& valueName,
                      const std::wstring& value,
                      std::wstring* error) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(
        root, keyPath.c_str(), 0, nullptr, 0,
        KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        setError(error, registryFailure(L"Create", keyPath, status));
        return false;
    }

    status = RegSetValueExW(
        key,
        valueName.empty() ? nullptr : valueName.c_str(),
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));

    RegCloseKey(key);

    if (status != ERROR_SUCCESS) {
        setError(error, L"Write registry value \"" + valueName
            + L"\" under \"" + keyPath + L"\" failed (error "
            + std::to_wstring(status) + L").");
        return false;
    }
    return true;
}

bool writeMarkerValue(HKEY root,
                      const std::wstring& keyPath,
                      const std::wstring& valueName,
                      std::wstring* error) {
    HKEY key = nullptr;
    LSTATUS status = RegCreateKeyExW(
        root, keyPath.c_str(), 0, nullptr, 0,
        KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status != ERROR_SUCCESS) {
        setError(error, registryFailure(L"Create", keyPath, status));
        return false;
    }

    status = RegSetValueExW(key, valueName.c_str(), 0, REG_NONE, nullptr, 0);
    RegCloseKey(key);

    if (status != ERROR_SUCCESS) {
        setError(error, L"Write registry marker \"" + valueName
            + L"\" under \"" + keyPath + L"\" failed (error "
            + std::to_wstring(status) + L").");
        return false;
    }
    return true;
}

bool queryValue(HKEY root,
                const std::wstring& keyPath,
                const std::wstring& valueName,
                DWORD& type,
                std::vector<BYTE>& data,
                LSTATUS* outStatus = nullptr) {
    HKEY key = nullptr;
    LSTATUS status = RegOpenKeyExW(
        root, keyPath.c_str(), 0, KEY_QUERY_VALUE, &key);
    if (status != ERROR_SUCCESS) {
        if (outStatus) *outStatus = status;
        return false;
    }

    DWORD dataSize = 0;
    status = RegQueryValueExW(
        key,
        valueName.empty() ? nullptr : valueName.c_str(),
        nullptr,
        &type,
        nullptr,
        &dataSize);
    if (status != ERROR_SUCCESS) {
        RegCloseKey(key);
        if (outStatus) *outStatus = status;
        return false;
    }

    data.assign(dataSize, 0);
    if (dataSize > 0) {
        status = RegQueryValueExW(
            key,
            valueName.empty() ? nullptr : valueName.c_str(),
            nullptr,
            &type,
            data.data(),
            &dataSize);
        if (status != ERROR_SUCCESS) {
            RegCloseKey(key);
            if (outStatus) *outStatus = status;
            return false;
        }
        data.resize(dataSize);
    }

    RegCloseKey(key);
    if (outStatus) *outStatus = ERROR_SUCCESS;
    return true;
}

bool readStringValue(HKEY root,
                     const std::wstring& keyPath,
                     const std::wstring& valueName,
                     std::wstring& outValue) {
    DWORD type = 0;
    std::vector<BYTE> data;
    if (!queryValue(root, keyPath, valueName, type, data)) {
        return false;
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        return false;
    }

    const size_t charCount = data.size() / sizeof(wchar_t);
    std::wstring value(
        reinterpret_cast<const wchar_t*>(data.data()),
        charCount);
    while (!value.empty() && value.back() == L'\0') {
        value.pop_back();
    }
    outValue = std::move(value);
    return true;
}

bool writeStringIfUnsetOrOwned(HKEY root,
                               const std::wstring& keyPath,
                               const std::wstring& valueName,
                               const std::wstring& value,
                               const std::wstring& ownedValue,
                               std::wstring* error) {
    std::wstring existing;
    if (readStringValue(root, keyPath, valueName, existing)
        && !existing.empty()
        && existing != ownedValue) {
        // Preserve a user/third-party association or custom metadata.
        return true;
    }
    return writeStringValue(root, keyPath, valueName, value, error);
}

bool valueExists(HKEY root,
                 const std::wstring& keyPath,
                 const std::wstring& valueName) {
    DWORD type = 0;
    std::vector<BYTE> data;
    return queryValue(root, keyPath, valueName, type, data);
}

bool deleteValueIfStringEquals(HKEY root,
                               const std::wstring& keyPath,
                               const std::wstring& valueName,
                               const std::wstring& expected,
                               std::wstring* error) {
    DWORD type = 0;
    std::vector<BYTE> data;
    LSTATUS status = ERROR_SUCCESS;
    if (!queryValue(root, keyPath, valueName, type, data, &status)) {
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        setError(error, registryFailure(L"Read", keyPath, status));
        return false;
    }

    if (type != REG_SZ) {
        return true;
    }

    const size_t charCount = data.size() / sizeof(wchar_t);
    std::wstring existing(
        reinterpret_cast<const wchar_t*>(data.data()),
        charCount);
    while (!existing.empty() && existing.back() == L'\0') {
        existing.pop_back();
    }
    if (existing != expected) {
        return true;
    }

    HKEY key = nullptr;
    status = RegOpenKeyExW(root, keyPath.c_str(), 0, KEY_SET_VALUE, &key);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return true;
    }
    if (status != ERROR_SUCCESS) {
        setError(error, registryFailure(L"Open", keyPath, status));
        return false;
    }

    status = RegDeleteValueW(
        key, valueName.empty() ? nullptr : valueName.c_str());
    RegCloseKey(key);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        setError(error, L"Delete registry value \"" + valueName
            + L"\" under \"" + keyPath + L"\" failed (error "
            + std::to_wstring(status) + L").");
        return false;
    }
    return true;
}

bool deleteMarkerValue(HKEY root,
                       const std::wstring& keyPath,
                       const std::wstring& valueName,
                       std::wstring* error) {
    DWORD type = 0;
    std::vector<BYTE> data;
    LSTATUS status = ERROR_SUCCESS;
    if (!queryValue(root, keyPath, valueName, type, data, &status)) {
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        setError(error, registryFailure(L"Read", keyPath, status));
        return false;
    }

    const bool isUnmodifiedMarker =
        (type == REG_NONE && data.empty())
        || (type == REG_SZ && (data.size() <= sizeof(wchar_t)));
    if (!isUnmodifiedMarker) {
        // The value was repurposed by another application; leave it alone.
        return true;
    }

    HKEY key = nullptr;
    status = RegOpenKeyExW(root, keyPath.c_str(), 0, KEY_SET_VALUE, &key);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        return true;
    }
    if (status != ERROR_SUCCESS) {
        setError(error, registryFailure(L"Open", keyPath, status));
        return false;
    }

    status = RegDeleteValueW(key, valueName.c_str());
    RegCloseKey(key);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        setError(error, L"Delete registry marker \"" + valueName
            + L"\" under \"" + keyPath + L"\" failed (error "
            + std::to_wstring(status) + L").");
        return false;
    }
    return true;
}

void removeKeyIfEmpty(HKEY root, const std::wstring& keyPath) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, keyPath.c_str(), 0, KEY_READ, &key)
        != ERROR_SUCCESS) {
        return;
    }

    DWORD subKeyCount = 0;
    DWORD valueCount = 0;
    const LSTATUS status = RegQueryInfoKeyW(
        key, nullptr, nullptr, nullptr, &subKeyCount, nullptr, nullptr,
        &valueCount, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);

    if (status == ERROR_SUCCESS && valueCount == 0 && subKeyCount == 0) {
        // Non-recursive delete: if another process added a value/subkey in
        // the meantime, Windows refuses and the entry is preserved.
        RegDeleteKeyW(root, keyPath.c_str());
    }
}

void removeEmptyKeys(HKEY root,
                     std::initializer_list<std::wstring> keysDeepestFirst) {
    for (const auto& key : keysDeepestFirst) {
        removeKeyIfEmpty(root, key);
    }
}

void notifyShellAssociationChanged() {
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

std::wstring resolveExecutable(const std::wstring& requested) {
    const std::wstring cleaned = stripSurroundingQuotes(requested);
    return cleaned.empty() ? currentExecutablePath() : cleaned;
}

} // namespace

std::wstring currentExecutablePath() {
    std::vector<wchar_t> buffer(MAX_PATH);

    while (true) {
        const DWORD length = GetModuleFileNameW(
            nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return {};
        }
        if (length < buffer.size()) {
            return std::wstring(buffer.data(), length);
        }
        buffer.resize(buffer.size() * 2);
    }
}

std::wstring buildOpenCommand(const std::wstring& executablePath) {
    const std::wstring path = stripSurroundingQuotes(executablePath);
    if (path.empty()) {
        return {};
    }
    return L"\"" + path + L"\" \"%1\"";
}

std::wstring buildIconLocation(const std::wstring& executablePath) {
    const std::wstring path = stripSurroundingQuotes(executablePath);
    if (path.empty()) {
        return {};
    }
    return L"\"" + path + L"\",-"
        + std::to_wstring(kPackageIconResourceId);
}

bool registerAssociation(const std::wstring& executablePath,
                         std::wstring* error) {
    if (error) {
        error->clear();
    }

    const std::wstring exePath = resolveExecutable(executablePath);
    if (exePath.empty()) {
        setError(error, L"Could not determine the Animura executable path.");
        return false;
    }

    const std::wstring openCommand = buildOpenCommand(exePath);
    const std::wstring iconLocation = buildIconLocation(exePath);
    bool ok = true;

    auto writeOrRecord = [&](const std::wstring& keyPath,
                             const std::wstring& valueName,
                             const std::wstring& value,
                             const std::wstring& ownedValue,
                             bool preserveOther) {
        std::wstring writeError;
        const bool written = preserveOther
            ? writeStringIfUnsetOrOwned(
                  HKEY_CURRENT_USER, keyPath, valueName,
                  value, ownedValue, &writeError)
            : writeStringValue(
                  HKEY_CURRENT_USER, keyPath, valueName,
                  value, &writeError);
        if (!written) {
            ok = false;
            setError(error, writeError);
        }
    };

    auto writeMarkerOrRecord = [&](const std::wstring& keyPath,
                                   const std::wstring& valueName) {
        std::wstring writeError;
        if (!writeMarkerValue(
                HKEY_CURRENT_USER, keyPath, valueName, &writeError)) {
            ok = false;
            setError(error, writeError);
        }
    };

    // Extension -> ProgID. Only claim the default association when no other
    // application has claimed it; never overwrite a user's selected handler.
    writeOrRecord(kExtensionKey, L"", kProgId, kProgId, true);
    writeOrRecord(kExtensionKey, L"Content Type", kContentType,
                  kContentType, true);
    writeMarkerOrRecord(kOpenWithProgIdsKey, kProgId);

    // ProgID registration and shell open command.
    writeOrRecord(kProgIdKey, L"", kDescription, kDescription, false);
    writeOrRecord(kProgIdIconKey, L"", iconLocation, iconLocation, false);
    writeOrRecord(kProgIdCommandKey, L"", openCommand, openCommand, false);

    // Classic Applications\Animura.exe registration for Open With.
    writeOrRecord(kApplicationKey, L"FriendlyAppName",
                  kApplicationName, kApplicationName, false);
    writeOrRecord(kApplicationIconKey, L"", iconLocation,
                  iconLocation, false);
    writeMarkerOrRecord(kApplicationTypesKey, kExtension);
    writeOrRecord(kApplicationCommandKey, L"", openCommand,
                  openCommand, false);

    // Default Apps capabilities (also helps Windows list Animura in the
    // "Choose an app" / Default apps UI without touching UserChoice).
    writeOrRecord(kCapabilitiesKey, L"ApplicationName",
                  kApplicationName, kApplicationName, false);
    writeOrRecord(kCapabilitiesKey, L"ApplicationDescription",
                  kApplicationDescription, kApplicationDescription, false);
    writeOrRecord(kCapabilitiesKey, L"ApplicationIcon",
                  iconLocation, iconLocation, false);
    writeOrRecord(kFileAssociationsKey, kExtension,
                  kProgId, kProgId, false);
    writeOrRecord(kRegisteredApplicationsKey, kApplicationName,
                  kCapabilitiesRegistrationValue,
                  kCapabilitiesRegistrationValue, false);

    if (ok) {
        notifyShellAssociationChanged();
    }
    return ok;
}

bool unregisterAssociation(const std::wstring& executablePath,
                           std::wstring* error) {
    if (error) {
        error->clear();
    }

    const std::wstring exePath = resolveExecutable(executablePath);
    const std::wstring openCommand = buildOpenCommand(exePath);
    const std::wstring iconLocation = buildIconLocation(exePath);
    bool ok = true;

    auto deleteStringOrRecord = [&](const std::wstring& keyPath,
                                    const std::wstring& valueName,
                                    const std::wstring& expected) {
        std::wstring deleteError;
        if (!deleteValueIfStringEquals(
                HKEY_CURRENT_USER, keyPath, valueName,
                expected, &deleteError)) {
            ok = false;
            setError(error, deleteError);
        }
    };

    auto deleteMarkerOrRecord = [&](const std::wstring& keyPath,
                                    const std::wstring& valueName) {
        std::wstring deleteError;
        if (!deleteMarkerValue(
                HKEY_CURRENT_USER, keyPath, valueName, &deleteError)) {
            ok = false;
            setError(error, deleteError);
        }
    };

    // Extension values, preserving any user/third-party association.
    deleteStringOrRecord(kExtensionKey, L"", kProgId);
    deleteStringOrRecord(kExtensionKey, L"Content Type", kContentType);
    deleteMarkerOrRecord(kOpenWithProgIdsKey, kProgId);

    // ProgID shell data. Each value is only removed if it is still exactly
    // what Animura wrote for this executable.
    deleteStringOrRecord(kProgIdKey, L"", kDescription);
    deleteStringOrRecord(kProgIdIconKey, L"", iconLocation);
    deleteStringOrRecord(kProgIdCommandKey, L"", openCommand);

    // Applications\Animura.exe: skip the whole branch if its command was
    // modified (for example, by another installation of the same exe name).
    std::wstring applicationCommand;
    const bool applicationCommandExists = readStringValue(
        HKEY_CURRENT_USER, kApplicationCommandKey, L"", applicationCommand);
    if (!applicationCommandExists || applicationCommand == openCommand) {
        deleteStringOrRecord(kApplicationKey, L"FriendlyAppName",
                             kApplicationName);
        deleteStringOrRecord(kApplicationIconKey, L"", iconLocation);
        deleteStringOrRecord(kApplicationCommandKey, L"", openCommand);
        deleteMarkerOrRecord(kApplicationTypesKey, kExtension);
    }

    // Capabilities / RegisteredApplications entries.
    deleteStringOrRecord(kCapabilitiesKey, L"ApplicationName",
                         kApplicationName);
    deleteStringOrRecord(kCapabilitiesKey, L"ApplicationDescription",
                         kApplicationDescription);
    deleteStringOrRecord(kCapabilitiesKey, L"ApplicationIcon",
                         iconLocation);
    deleteStringOrRecord(kFileAssociationsKey, kExtension, kProgId);
    deleteStringOrRecord(kRegisteredApplicationsKey, kApplicationName,
                         kCapabilitiesRegistrationValue);

    // Remove only keys that are now completely empty.
    removeEmptyKeys(HKEY_CURRENT_USER, {
        kProgIdCommandKey,
        L"Software\\Classes\\Animura.ModulePackage\\shell\\open",
        L"Software\\Classes\\Animura.ModulePackage\\shell",
        kProgIdIconKey,
        kProgIdKey,
        kApplicationCommandKey,
        L"Software\\Classes\\Applications\\Animura.exe\\shell\\open",
        L"Software\\Classes\\Applications\\Animura.exe\\shell",
        kApplicationIconKey,
        kApplicationTypesKey,
        kApplicationKey,
        L"Software\\Classes\\Applications\\Animura.exe",
        kFileAssociationsKey,
        kCapabilitiesKey,
        L"Software\\Animura",
        L"Software\\Classes\\.animod\\OpenWithProgids",
        kExtensionKey,
    });

    notifyShellAssociationChanged();
    return ok;
}

bool isAssociationRegistered(const std::wstring& executablePath) {
    const std::wstring exePath = resolveExecutable(executablePath);
    if (exePath.empty()) {
        return false;
    }

    std::wstring value;
    if (!readStringValue(HKEY_CURRENT_USER, kExtensionKey, L"", value)
        || value != kProgId) {
        return false;
    }
    if (!readStringValue(HKEY_CURRENT_USER, kProgIdCommandKey, L"", value)
        || value != buildOpenCommand(exePath)) {
        return false;
    }
    if (!readStringValue(HKEY_CURRENT_USER, kApplicationCommandKey, L"", value)
        || value != buildOpenCommand(exePath)) {
        return false;
    }
    return valueExists(HKEY_CURRENT_USER, kOpenWithProgIdsKey, kProgId);
}

} // namespace animura::file_association
