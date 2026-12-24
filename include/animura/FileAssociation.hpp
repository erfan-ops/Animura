#pragma once

#include <string>

/**
 * @file FileAssociation.hpp
 * @brief Per-user Windows file association registration for `.animod` packages.
 *
 * Animura module packages use the `.animod` extension. An `.animod` file is a
 * regular ZIP archive; this module only owns the Windows shell integration
 * (ProgID, Open With entry, icon, and open command). Archive handling stays in
 * ZipExtractor so `.zip` and `.animod` share the same installation pipeline.
 *
 * All registry writes target HKEY_CURRENT_USER\Software\Classes. This keeps
 * installation per-user (no elevation required) and avoids the protected
 * Explorer `UserChoice` key, which applications must never modify directly.
 */
namespace animura::file_association {

/** File extension registered for Animura module packages. */
inline constexpr wchar_t kExtension[] = L".animod";

/** Registered ProgID used as the association for `.animod`. */
inline constexpr wchar_t kProgId[] = L"Animura.ModulePackage";

/** Human-readable file type description shown by Windows Explorer. */
inline constexpr wchar_t kDescription[] = L"Animura Wallpaper Module Package";

/** Application name used in Open With and the Default Apps UI. */
inline constexpr wchar_t kApplicationName[] = L"Animura";

/** Executable filename registered under Applications\. */
inline constexpr wchar_t kExecutableName[] = L"Animura.exe";

/** Resource ID of the dedicated `.animod` icon in Animura.exe. */
inline constexpr int kPackageIconResourceId = 102;

/** MIME content type written alongside the extension. */
inline constexpr wchar_t kContentType[] = L"application/x-animura-module";

/**
 * @brief Returns the absolute path of the currently running executable.
 *
 * Uses GetModuleFileNameW with a dynamically growing buffer so long paths are
 * not truncated at MAX_PATH.
 */
std::wstring currentExecutablePath();

/**
 * @brief Builds the quoted shell open command for an executable path.
 *
 * Both the executable and `%1` are quoted so paths containing spaces are
 * passed to Animura as a single argument.
 *
 * @param executablePath Absolute path to Animura.exe.
 * @return Command string, e.g. `"C:\Program Files\Animura\Animura.exe" "%1"`.
 */
std::wstring buildOpenCommand(const std::wstring& executablePath);

/**
 * @brief Builds the DefaultIcon value pointing at the package icon resource.
 *
 * @param executablePath Absolute path to Animura.exe.
 * @return Icon location, e.g. `"C:\Program Files\Animura\Animura.exe",-102`.
 */
std::wstring buildIconLocation(const std::wstring& executablePath);

/**
 * @brief Registers Animura as an Open With handler and `.animod` association.
 *
 * Writes the ProgID, application registration, OpenWithProgids marker, and
 * Default Apps capabilities for the current user. If another application
 * already owns the `.animod` default association, the existing default is
 * preserved; Animura is still added to Open With. The protected UserChoice
 * key is never read or written.
 *
 * @param executablePath Path to Animura.exe. Empty uses the running executable.
 * @param error Optional output describing the first failure.
 * @return true when all required values were written successfully.
 */
bool registerAssociation(
    const std::wstring& executablePath = {},
    std::wstring* error = nullptr);

/**
 * @brief Safely removes only Animura-owned registry entries for `.animod`.
 *
 * Values are removed only when they still match what Animura wrote. If a user
 * or another application modified the association, command, icon, or added
 * custom values, those entries are preserved. Empty keys are removed only when
 * no values or subkeys remain. UserChoice is never touched.
 *
 * @param executablePath Path to Animura.exe. Empty uses the running executable.
 * @param error Optional output describing the first failure.
 * @return true when cleanup completed (missing entries count as success).
 */
bool unregisterAssociation(
    const std::wstring& executablePath = {},
    std::wstring* error = nullptr);

/**
 * @brief Checks whether the current user's association points at Animura.
 *
 * @param executablePath Path to Animura.exe. Empty uses the running executable.
 */
bool isAssociationRegistered(const std::wstring& executablePath = {});

} // namespace animura::file_association
