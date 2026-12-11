// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// What QML sees of the system: is the panel link up, and starting or stopping it
// (the boot script beside the root, $IKPANEL_BOOT or ~/idroid/boot.sh).
#pragma once
#include <QObject>

class Ios : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
  Q_PROPERTY(bool panelOn READ panelOn NOTIFY panelOnChanged)
  Q_PROPERTY(bool starting READ starting NOTIFY startingChanged)
 public:
  using QObject::QObject;
  bool connected() const { return connected_; }
  bool panelOn() const { return panelOn_; }
  bool starting() const { return starting_; }

 public slots:
  void setConnected(bool c);
  void setPanelOn(bool on);
  void start();
  void stop();

 signals:
  void connectedChanged();
  void panelOnChanged();
  void startingChanged();

 private:
  void run(const QStringList& args);
  bool connected_ = false, panelOn_ = true, starting_ = false;
};
