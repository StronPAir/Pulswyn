#pragma once
#include <QCoreApplication>

inline QString L(const char *text) {
  return QCoreApplication::translate("Pulswyn", text);
}
