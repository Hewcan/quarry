#include "quarry/mods/mod_manifest.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace quarry::mods {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("ModManifest", text);
}

ModManifestParse fail(const QString &message)
{
    ModManifestParse result;
    result.error = message;
    return result;
}

} // namespace

ModManifestParse parseModManifest(const QByteArray &json, const QString &directory)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return fail(tr("The mod manifest is not a valid JSON object."));
    }
    const QJsonObject object = document.object();

    ModManifest manifest;
    manifest.directory = QDir(directory).absolutePath();
    manifest.id = object.value(QLatin1String("id")).toString();
    static const QRegularExpression idPattern(QStringLiteral("^[a-z0-9][a-z0-9._-]{0,63}$"));
    if (!idPattern.match(manifest.id).hasMatch()) {
        return fail(tr("The mod id is missing or invalid (use lowercase letters, digits, '.', '_' "
                       "and '-', up to 64 characters)."));
    }
    manifest.name = object.value(QLatin1String("name")).toString().trimmed();
    if (manifest.name.isEmpty()) {
        manifest.name = manifest.id;
    }
    manifest.version = object.value(QLatin1String("version")).toString();
    manifest.description = object.value(QLatin1String("description")).toString();

    // The script must live inside the mod's own folder.
    const QString cleaned
        = QDir::cleanPath(object.value(QLatin1String("main")).toString(QStringLiteral("main.js")));
    if (cleaned.isEmpty() || QDir::isAbsolutePath(cleaned)
        || cleaned.startsWith(QLatin1String("..")) || cleaned.contains(QLatin1Char(':'))) {
        return fail(tr("The mod's main file must be a relative path inside its folder."));
    }
    manifest.mainFile = cleaned;

    const QJsonValue permissions = object.value(QLatin1String("permissions"));
    if (!permissions.isUndefined() && !permissions.isArray()) {
        return fail(tr("The mod's permissions must be a list."));
    }
    for (const QJsonValue &value : permissions.toArray()) {
        const std::optional<ModPermission> permission = modPermissionFromId(value.toString());
        if (!permission) {
            return fail(tr("The mod asks for an unknown permission: %1").arg(value.toString()));
        }
        if (!manifest.permissions.contains(*permission)) {
            manifest.permissions.append(*permission);
        }
    }

    ModManifestParse result;
    result.manifest = manifest;
    return result;
}

} // namespace quarry::mods
