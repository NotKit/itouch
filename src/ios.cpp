// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "ios.h"

#include <QGuiApplication>
#include <QProcess>
#include <QScreen>

#include "paths.h"

// The click's boot.sh, or $IKPANEL_BOOT (a ~/idroid layout's, which needs no ITOUCH_*).
static QString bootScript() {
  QString s = qEnvironmentVariable("IKPANEL_BOOT");
  return s.isEmpty() ? paths::bootScript() : s;
}

void Ios::setConnected(bool c) {
  if (c && starting_) {
    starting_ = false;
    emit startingChanged();
  }
  if (c != connected_) {
    connected_ = c;
    emit connectedChanged();
  }
}

void Ios::setPanelOn(bool on) {
  if (on != panelOn_) {
    panelOn_ = on;
    emit panelOnChanged();
  }
}

// The Mac's panel (ikernel --panel WxH@PPI): this screen turned landscape, as iDroid's
// Device.macPanelGeometry. At most 2560 wide, even sizes; 1920x1080 below 1280x720.
static QString macPanel() {
  const QScreen* s = QGuiApplication::primaryScreen();
  if (!s) return QStringLiteral("1920x1080@416");
  const QSize px = s->size() * s->devicePixelRatio();
  int w = qMax(px.width(), px.height()), h = qMin(px.width(), px.height());
  if (w < 1280 || h < 720) w = 1920, h = 1080;
  if (w > 2560) h = qRound(h * (2560.0 / w)), w = 2560;
  w &= ~1, h &= ~1;
  const int dpi = qRound(s->physicalDotsPerInch());
  return QStringLiteral("%1x%2@%3").arg(w).arg(h).arg(dpi >= 120 && dpi <= 1000 ? dpi : 416);
}

void Ios::run(const QStringList& args) {
  // Detached: the system outlives this window (Lomiri may stop or close it).
  QProcess p;
  p.setProgram(QStringLiteral("/bin/sh"));
  p.setArguments(QStringList{bootScript()} + args);
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  if (!qEnvironmentVariableIsSet("IKPANEL_BOOT")) {
    env.insert(QStringLiteral("ITOUCH_APP"), paths::app());
    env.insert(QStringLiteral("ITOUCH_DATA"), paths::data());
  }
  env.insert(QStringLiteral("ITOUCH_MAC_PANEL"), macPanel());
  // Not the app's: Lomiri's app environment is no business of iOS's processes.
  env.remove(QStringLiteral("LD_LIBRARY_PATH"));
  env.remove(QStringLiteral("QML2_IMPORT_PATH"));
  p.setProcessEnvironment(env);
  p.setStandardOutputFile(paths::data() + QStringLiteral("/boot.log"));
  p.setStandardErrorFile(paths::data() + QStringLiteral("/boot.log"), QIODevice::Append);
  p.startDetached();
}

void Ios::start() {
  run({});
  starting_ = true;
  emit startingChanged();
}

void Ios::stop() {
  run({QStringLiteral("stop")});
  if (starting_) {
    starting_ = false;
    emit startingChanged();
  }
}
