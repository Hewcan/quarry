#include "connection_url.h"

#include "connection_form_model.h"

#include <QHostAddress>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>

namespace quarry::ui {

namespace {

QString decoded(QStringView text)
{
    return QUrl::fromPercentEncoding(text.toUtf8());
}

QString encoded(const QString &text)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(text));
}

bool isIpv6(const QString &host)
{
    return QHostAddress(host).protocol() == QAbstractSocket::IPv6Protocol;
}

QStringList schemesOf(const QString &providerId)
{
    if (providerId == QLatin1String("postgres"))
        return { QStringLiteral("postgresql"), QStringLiteral("postgres") };
    if (providerId == QLatin1String("mysql"))
        return { QStringLiteral("mysql"), QStringLiteral("mariadb") };
    if (providerId == QLatin1String("mssql"))
        return { QStringLiteral("sqlserver"), QStringLiteral("mssql") };
    return { providerId };
}

bool isPasswordName(const QString &name)
{
    return name == QLatin1String("password") || name == QLatin1String("passwd")
        || name == QLatin1String("pwd");
}

// `sslpassword`, `access_token`...: the unused parameters are stored in plain text.
bool looksSecret(const QString &name)
{
    static const QRegularExpression kWords(
        QStringLiteral("password|passwd|pwd|passphrase|secret|token"));
    return name.contains(kWords);
}

} // namespace

QString ConnectionUrl::schemeFor(const QString &providerId)
{
    return schemesOf(providerId).constFirst();
}

std::vector<ConnectionUrl::Param> ConnectionUrl::parseParams(QStringView query)
{
    std::vector<Param> out;
    for (const QStringView part : query.split(u'&', Qt::SkipEmptyParts)) {
        const qsizetype equals = part.indexOf(u'=');
        out.push_back({ decoded(equals < 0 ? part : part.first(equals)),
                        equals < 0 ? QString() : decoded(part.sliced(equals + 1)),
                        part.toString() });
    }
    return out;
}

QString ConnectionUrl::format(const QString &scheme, const QString &server, const QString &port,
                              const QString &database, const QString &rawParams)
{
    QString host = server;
    if (host.startsWith(u'[') && host.endsWith(u']'))
        host = host.sliced(1, host.size() - 2);
    QString out = scheme + QLatin1String("://");
    out += isIpv6(host)
        ? u'[' + QString::fromLatin1(QUrl::toPercentEncoding(host, QByteArrayLiteral(":"))) + u']'
        : encoded(server);
    if (!port.isEmpty())
        out += u':' + encoded(port);
    if (!database.isEmpty())
        out += u'/' + encoded(database);
    if (!rawParams.isEmpty())
        out += u'?' + rawParams;
    return out;
}

ConnectionUrl ConnectionUrl::parse(const QString &text, const QString &providerId)
{
    ConnectionUrl out;
    auto invalid = [&out](const QString &message) {
        out.error = message;
        return out;
    };
    const QString url = text.trimmed();
    if (url.isEmpty())
        return invalid(ConnectionFormModel::tr("Enter the connection URL."));

    const qsizetype schemeEnd = url.indexOf(QLatin1String("://"));
    out.scheme = url.left(std::max<qsizetype>(schemeEnd, 0)).toLower();
    if (schemeEnd < 0 || !schemesOf(providerId).contains(out.scheme))
        return invalid(ConnectionFormModel::tr("The URL must start with %1.")
                           .arg(schemeFor(providerId) + QLatin1String("://")));

    static const QRegularExpression kBadPercent(QStringLiteral("%(?![0-9A-Fa-f]{2})"));
    static const QRegularExpression kAuthorityEnd(QStringLiteral("[/?]"));
    const QStringView rest = QStringView(url).sliced(schemeEnd + 3);
    qsizetype authorityEnd = rest.indexOf(kAuthorityEnd);
    if (authorityEnd < 0)
        authorityEnd = rest.size();
    QStringView authority = rest.first(authorityEnd);
    QStringView path = rest.sliced(authorityEnd);
    QStringView query;
    if (const qsizetype mark = path.indexOf(u'?'); mark >= 0) {
        query = path.sliced(mark + 1);
        path = path.first(mark);
    }
    if (path.startsWith(u'/'))
        path = path.sliced(1);
    // A `/`, `?` or `@` written as such in the password would leave a part of it in the database
    // name or the parameters, which are shown and stored.
    if (url.contains(kBadPercent) || path.contains(u'/') || path.contains(u'@')
        || query.contains(u'@'))
        return invalid(ConnectionFormModel::tr("Encode the special characters of the URL: % as "
                                               "%25, @ as %40, / as %2F and ? as %3F."));

    if (const qsizetype at = authority.lastIndexOf(u'@'); at >= 0) {
        const QStringView userInfo = authority.first(at);
        authority = authority.sliced(at + 1);
        const qsizetype colon = userInfo.indexOf(u':');
        out.user = decoded(colon < 0 ? userInfo : userInfo.first(colon));
        if (colon >= 0)
            out.password = decoded(userInfo.sliced(colon + 1));
    }

    QStringView port;
    bool hasPort = false;
    if (authority.startsWith(u'[')) {
        const qsizetype close = authority.indexOf(u']');
        out.server = close < 0 ? QString() : decoded(authority.first(close).sliced(1));
        const QStringView after = close < 0 ? QStringView() : authority.sliced(close + 1);
        if (!isIpv6(out.server) || (!after.isEmpty() && !after.startsWith(u':')))
            return invalid(ConnectionFormModel::tr(
                "Write an IPv6 address between brackets, for example [::1]."));
        hasPort = !after.isEmpty();
        if (hasPort)
            port = after.sliced(1);
    } else {
        if (authority.count(u':') > 1)
            return invalid(ConnectionFormModel::tr(
                "Write an IPv6 address between brackets, for example [::1]."));
        const qsizetype colon = authority.indexOf(u':');
        hasPort = colon >= 0;
        out.server = decoded(hasPort ? authority.first(colon) : authority);
        if (hasPort)
            port = authority.sliced(colon + 1);
    }
    if (out.server.trimmed().isEmpty())
        return invalid(ConnectionFormModel::tr("The URL has no server. Write it like %1.")
                           .arg(schemeFor(providerId) + QLatin1String("://server/database")));
    if (hasPort) {
        bool ok = false;
        const int number = port.toInt(&ok);
        if (!ok || number < 1 || number > 65535)
            return invalid(ConnectionFormModel::tr(
                "The port of the URL must be a number between 1 and 65535."));
        out.port = QString::number(number);
    }
    out.database = decoded(path);

    for (Param &param : parseParams(query)) {
        const QString name = param.name.toLower();
        if (isPasswordName(name))
            out.password = param.value;
        else if (looksSecret(name))
            return invalid(
                ConnectionFormModel::tr("Remove \"%1\" from the URL: Quarry does not save secrets "
                                        "in it.")
                    .arg(param.name));
        else
            out.params.push_back(std::move(param));
    }
    return out;
}

} // namespace quarry::ui
