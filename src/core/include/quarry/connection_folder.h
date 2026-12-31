#pragma once

#include <QList>
#include <QMetaType>
#include <QString>
#include <QUuid>

namespace quarry {

// A one-level folder of saved connections (no nesting).
struct ConnectionFolder
{
    QUuid id; // null = new; ConnectionStore generates one
    QString name; // non-empty and unique, ignoring case
    bool collapsed = false; // how the user left it in the tree
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::ConnectionFolder)
Q_DECLARE_METATYPE(QList<quarry::ConnectionFolder>)
