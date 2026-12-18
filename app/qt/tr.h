// T(<texto en español>): el texto en el idioma elegido, como QString. Ver app/i18n.h.
#pragma once

#include <QString>
#include "i18n.h"

inline QString T(const char* spanish) { return QString::fromUtf8(I18n::tr(spanish)); }
