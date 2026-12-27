#pragma once

#include <quarry/result.h>

#include <QCoreApplication>
#include <QStringList>

#include <functional>

namespace quarry {

// Translation context shared by the data file import sources.
struct DataFileText
{
    Q_DECLARE_TR_FUNCTIONS(quarry::DataFileImport)
};

inline Error dataFileError(ErrorKind kind, const QString &message, const QString &detail = {})
{
    return Error { kind, message, detail, {}, {} };
}

// One record of a file or one non-empty row of a sheet; `line` is 1-based. false stops reading.
using DataRowHandler = std::function<bool(const QStringList &fields, qint64 line)>;

} // namespace quarry
