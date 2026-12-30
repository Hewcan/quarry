#pragma once

#include <QString>
#include <QStringView>

#include <vector>

namespace quarry::ui {

// A connection URL (`mysql://user:password@host:3306/database?name=value`) split in its parts, all
// of them decoded. An IPv6 server has no brackets here.
struct ConnectionUrl
{
    struct Param
    {
        QString name;
        QString value;
        QString raw; // as written, to keep it untouched
    };

    QString scheme;
    QString user;
    QString password; // also from a `password`, `passwd` or `pwd` parameter
    QString server;
    QString port; // empty = not written
    QString database;
    std::vector<Param> params;
    QString error; // plain message for the user; empty = the URL is valid

    // The scheme Quarry writes for an engine; it also reads the usual synonyms (`mariadb`...).
    static QString schemeFor(const QString &providerId);
    static ConnectionUrl parse(const QString &text, const QString &providerId);
    // Never has a user or a password: there is nowhere to pass them.
    static QString format(const QString &scheme, const QString &server, const QString &port,
                          const QString &database, const QString &rawParams);
    static std::vector<Param> parseParams(QStringView query);
};

} // namespace quarry::ui
