#pragma once
#include "i18n.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QSettings>
#include <QTranslator>

class Language final : public QTranslator {
  QJsonObject messages;
  QTranslator qt;

public:
  bool isEmpty() const override { return messages.isEmpty(); }
  QString translate(const char *, const char *source, const char *,
                    int) const override {
    return messages.value(QString::fromUtf8(source)).toString();
  }
  void apply() {
    qApp->removeTranslator(this);
    qApp->removeTranslator(&qt);
    messages = {};
    const auto pref = QSettings().value("ui/language", "system").toString();
    const bool ru =
        pref == "ru" ||
        (pref == "system" && QLocale::system().language() == QLocale::Russian);
    QLocale::setDefault(QLocale(ru ? QLocale::Russian : QLocale::English));
    if (ru) {
      if (qt.load("qtbase_ru",
                  QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        qApp->installTranslator(&qt);
    } else {
      for (auto name : {":/translations/en.json", ":/online/catalog_en.json"}) {
        QFile f(name);
        if (!f.open(QIODevice::ReadOnly))
          continue;
        auto map = QJsonDocument::fromJson(f.readAll()).object();
        for (auto it = map.begin(); it != map.end(); ++it)
          messages.insert(it.key(), it.value());
      }
      qApp->installTranslator(this);
    }
  }
};
