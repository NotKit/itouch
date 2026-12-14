// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Where things are: the installed click (programs, scripts, assets) and the app's data
// (settings files, and each device's home: root/, firmware/, logs), as boot.sh's ITOUCH_APP
// and ITOUCH_DATA (and ITOUCH_HOME).
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include "device.h"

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

// The device the app is now: the model in data()/device, none for the iPhone (index 0).
inline int currentDevice() {
  QFile f(data() + QStringLiteral("/device"));
  if (!f.open(QIODevice::ReadOnly)) return 0;
  const QString m = QString::fromUtf8(f.readAll()).trimmed();
  for (int i = 0; i < devices().size(); i++)
    if (devices()[i].model == m) return i;
  return 0;
}

// A device's root, firmware and logs, each model in a dir of its own (Device::dir).
inline QString home(const Device& d) { return data() + QLatin1Char('/') + d.dir(); }
inline QString root(const Device& d) { return home(d) + QStringLiteral("/root"); }
inline QString firmware(const Device& d) { return home(d) + QStringLiteral("/firmware"); }
inline QString bootScript() { return app() + QStringLiteral("/share/itouch/boot.sh"); }

}  // namespace paths
