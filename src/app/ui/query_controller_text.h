#pragma once

#include <quarry/result.h>

#include <QString>

namespace quarry::ui {

// The short, translated title of an error kind, shared by the QueryController implementation files.
QString kindText(ErrorKind kind);

// The SQL on one line, cut to a length that fits a history entry or a message.
QString preview(const QString &sql);

// A letter, a digit or an underscore: what a SQL word is made of.
bool isWordChar(QChar c);

// The error of a connection that was removed while a request was waiting for it.
Error gone();

} // namespace quarry::ui
