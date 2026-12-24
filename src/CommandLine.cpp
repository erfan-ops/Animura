/**
 * @file CommandLine.cpp
 * @brief Command-line parsing and single-instance IPC framing.
 */

#include <CommandLine.hpp>

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

namespace animura::command_line {

namespace {

bool equalsIgnoreCase(const QString& value, const char* expected) {
    return value.compare(QLatin1String(expected), Qt::CaseInsensitive) == 0;
}

} // namespace

bool isPackagePath(const QString& path) {
    return path.endsWith(QStringLiteral(".animod"), Qt::CaseInsensitive)
        || path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive);
}

QString normalizeFileArgument(const QString& raw) {
    QString cleaned = raw.trimmed();
    if (cleaned.size() >= 2
        && cleaned.front() == QLatin1Char('"')
        && cleaned.back() == QLatin1Char('"')) {
        cleaned = cleaned.mid(1, cleaned.size() - 2).trimmed();
    }

    if (cleaned.isEmpty()) {
        return {};
    }

    return QDir::toNativeSeparators(QFileInfo(cleaned).absoluteFilePath());
}

ParsedArguments parseArguments(const QStringList& arguments) {
    ParsedArguments parsed;

    // Index 0 is the executable path in QCoreApplication::arguments().
    for (int i = 1; i < arguments.size(); ++i) {
        const QString raw = arguments.at(i).trimmed();
        if (raw.isEmpty()) {
            continue;
        }

        if (equalsIgnoreCase(raw, "--startup")) {
            parsed.startup = true;
            continue;
        }
        if (equalsIgnoreCase(raw, "--register-file-association")) {
            parsed.registerFileAssociation = true;
            continue;
        }
        if (equalsIgnoreCase(raw, "--unregister-file-association")) {
            parsed.unregisterFileAssociation = true;
            continue;
        }

        // Ignore other switches. A package argument is the first positional
        // argument with a recognized package extension.
        if (raw.startsWith(QLatin1Char('-'))) {
            continue;
        }

        if (parsed.packagePath.isEmpty()) {
            const QString normalized = normalizeFileArgument(raw);
            if (isPackagePath(normalized)) {
                parsed.packagePath = normalized;
            }
        }
    }

    return parsed;
}

QByteArray encodeShowRequest() {
    QJsonObject request;
    request[QStringLiteral("action")] = QStringLiteral("show");
    return QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
}

QByteArray encodeOpenRequest(const QString& packagePath) {
    QJsonObject request;
    request[QStringLiteral("action")] = QStringLiteral("open");
    request[QStringLiteral("path")] = packagePath;
    return QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
}

IpcRequest decodeRequest(const QByteArray& data) {
    IpcRequest request;

    QByteArray frame = data;
    const int newlineIndex = frame.indexOf('\n');
    if (newlineIndex >= 0) {
        frame.truncate(newlineIndex);
    }
    frame = frame.trimmed();
    if (frame.isEmpty()) {
        return request;
    }

    // Compatibility with the original single-instance protocol.
    if (frame == "show") {
        request.valid = true;
        request.show = true;
        return request;
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(frame, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return request;
    }

    const QJsonObject obj = doc.object();
    const QString action = obj.value(QStringLiteral("action")).toString();
    if (action == QStringLiteral("show")) {
        request.valid = true;
        request.show = true;
    } else if (action == QStringLiteral("open")) {
        const QString path = obj.value(QStringLiteral("path")).toString();
        if (!path.isEmpty()) {
            request.valid = true;
            request.packagePath = path;
        }
    }

    return request;
}

} // namespace animura::command_line
