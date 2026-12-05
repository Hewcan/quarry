#pragma once

#include <quarry/result.h>

#include <QString>

namespace quarry::ui {

// The short, translated title of an error kind, shared by the QueryController implementation files.
QString kindText(ErrorKind kind);

} // namespace quarry::ui
