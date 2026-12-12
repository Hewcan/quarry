#include "mod_tools.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>

namespace quarry::cli {

namespace {

// Same rule as the manifest parser (docs/MODS.md): a folder name that is also a valid id.
bool validId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^[a-z0-9][a-z0-9._-]{0,63}$"));
    return pattern.match(id).hasMatch();
}

// "acme.sql-notes" -> "Sql notes"
QString displayName(const QString &id)
{
    QString name = id.section(QLatin1Char('.'), -1);
    name.replace(QLatin1Char('-'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    return name.isEmpty() ? id : name.left(1).toUpper() + name.mid(1);
}

bool writeFile(const QString &path, const QByteArray &data, QString *error)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        *error = QStringLiteral("Could not write %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

} // namespace

ScaffoldResult createModTemplate(const QString &parentDir, const QString &id)
{
    ScaffoldResult result;
    if (!validId(id)) {
        result.error = QStringLiteral("'%1' is not a valid mod id: use lowercase letters, digits, "
                                      "'.', '_' or '-', start with a letter or digit, up to 64 "
                                      "characters (for example acme.notes)")
                           .arg(id);
        return result;
    }
    const QString directory = QDir(parentDir).absoluteFilePath(id);
    if (QFileInfo::exists(directory)) {
        result.error = QStringLiteral("%1 already exists; nothing was changed")
                           .arg(QDir::toNativeSeparators(directory));
        return result;
    }
    result.directory = directory;

    const QString manifest = QStringLiteral(R"({
  "id": "%1",
  "name": "%2",
  "version": "0.1.0",
  "description": "Describe what this mod does in one sentence.",
  "apiVersion": 2,
  "main": "main.js",
  "permissions": ["ui.command", "ui.notify"]
}
)")
                                 .arg(id, displayName(id));

    const QString mainJs = QStringLiteral(R"(// %1. Made by `quarry mod new`; the full guide is `quarry --docs`.
// A mod only does what the permissions in mod.json allow, and its commands run when you choose them.
quarry.registerCommand('hello', 'Say hello', function () {
    console.log('hello ran');
    quarry.notify('Hello from %1');
});
)")
                                .arg(id);

    const QString testJs = QStringLiteral(R"(// Run with: quarry mod test <this folder>
// `mod` drives the mod with fake data; `test` and `assert` are the whole test API.
test('hello is a command and notifies', function () {
    assert(mod.commands().indexOf('hello') !== -1, 'hello should be registered');
    mod.invoke('hello');
    assert.equal(mod.notifications, ['Hello from %1']);
});
)")
                                .arg(id);

    const QList<std::pair<QString, QString>> files = {
        { QStringLiteral("mod.json"), manifest },
        { QStringLiteral("main.js"), mainJs },
        { QStringLiteral("tests/main.test.js"), testJs },
    };
    for (const auto &[name, text] : files) {
        if (!writeFile(directory + QLatin1Char('/') + name, text.toUtf8(), &result.error)) {
            return result;
        }
        result.files.append(name);
    }
    return result;
}

} // namespace quarry::cli
