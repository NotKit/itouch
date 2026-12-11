// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "ios.h"

#include <QDir>
#include <QProcess>

static QString bootScript() {
  QString s = qEnvironmentVariable("IKPANEL_BOOT");
  return s.isEmpty() ? QDir::homePath() + QStringLiteral("/idroid/boot.sh") : s;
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

void Ios::run(const QStringList& args) {
  // Detached: the system outlives this window (Lomiri may stop or close it).
  QProcess::startDetached(QStringLiteral("/bin/sh"), QStringList{bootScript()} + args);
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
