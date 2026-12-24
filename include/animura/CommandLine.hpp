#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

/**
 * @file CommandLine.hpp
 * @brief Command-line parsing and single-instance IPC message encoding.
 *
 * Animura accepts `--startup`, registration flags used by installers, and an
 * optional module package path. Windows passes file association arguments as
 * separate argv entries after unquoting, but tests and callers may also supply
 * surrounding quotes. These helpers keep parsing deterministic and safe for
 * paths containing spaces and additional flags.
 */
namespace animura::command_line {

/** Parsed command-line options relevant to application startup. */
struct ParsedArguments {
    /** True when launched from the HKCU Run entry (`--startup`). */
    bool startup = false;
    /** True when installer invoked registration-only mode. */
    bool registerFileAssociation = false;
    /** True when uninstaller invoked unregistration-only mode. */
    bool unregisterFileAssociation = false;
    /** Absolute path of the package argument, or empty if none was supplied. */
    QString packagePath;
};

/**
 * @brief Returns true if a path has a supported package extension.
 *
 * `.animod` is the registered package extension. `.zip` remains accepted as
 * an explicit command-line package because both use the same ZIP pipeline.
 */
bool isPackagePath(const QString& path);

/**
 * @brief Normalizes a file argument passed on the command line.
 *
 * Trims whitespace, removes one pair of surrounding quotes if present, and
 * resolves the path against the current working directory.
 */
QString normalizeFileArgument(const QString& raw);

/**
 * @brief Parses application arguments.
 *
 * @param arguments Arguments in QCoreApplication::arguments() form, where
 *                  index 0 is the executable path.
 */
ParsedArguments parseArguments(const QStringList& arguments);

/** Encodes a request to show the running instance's window. */
QByteArray encodeShowRequest();

/** Encodes a request to install a package in the running instance. */
QByteArray encodeOpenRequest(const QString& packagePath);

/** Decoded single-instance IPC request. */
struct IpcRequest {
    /** True when the payload was a recognized request. */
    bool valid = false;
    /** True for a show-window request. */
    bool show = false;
    /** Non-empty for an open-package request. */
    QString packagePath;
};

/**
 * @brief Decodes one newline-terminated IPC frame.
 *
 * Accepts the newline-delimited JSON protocol and the legacy plain `show`
 * message for compatibility with older clients.
 */
IpcRequest decodeRequest(const QByteArray& data);

} // namespace animura::command_line
