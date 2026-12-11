// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Where things are: the installed click (programs, scripts, assets) and the app's data
// (root/, firmware/, logs, settings files), as boot.sh's ITOUCH_APP and ITOUCH_DATA.
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace paths {

// The click's root: bin/ikpanel's parent, or $ITOUCH_APP.
inline QString app() {
  const QString e = qEnvironmentVariable("ITOUCH_APP");
  if (!e.isEmpty()) return e;
  return QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/..")).absolutePath();
}

// $ITOUCH_DATA, or ~/.local/share/<APP_ID's package>, made if missing.
inline QString data() {
  QString d = qEnvironmentVariable("ITOUCH_DATA");
  if (d.isEmpty()) {
    QString pkg = qEnvironmentVariable("APP_ID").section(QLatin1Char('_'), 0, 0);
    if (pkg.isEmpty()) pkg = QStringLiteral("itouch.thekit");
    d = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/') + pkg;
  }
  QDir().mkpath(d);
  return d;
}

inline QString root() { return data() + QStringLiteral("/root"); }
inline QString firmware() { return data() + QStringLiteral("/firmware"); }
inline QString bootScript() { return app() + QStringLiteral("/share/itouch/boot.sh"); }

}  // namespace paths
