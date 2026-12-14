// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The firmware made into iOS's root, as iDroid's FirmwareInstall.java: fwprep install into
// root.new, its "step NAME" and "progress N TOTAL" lines weighed by the device's install
// weights; root.new becomes root when it is whole. Each image goes once it is unpacked
// (FWPREP_DROP_IMAGES), so an install that fails part way needs the download again.
#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QVector>

class FirmwareInstall : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString phase READ phase NOTIFY changed)  // idle, running, done, failed
  Q_PROPERTY(QString step READ step NOTIFY changed)
  Q_PROPERTY(double progress READ progress NOTIFY changed)  // 0..1
  Q_PROPERTY(QString error READ error NOTIFY changed)
 public:
  using QObject::QObject;
  QString phase() const { return phase_; }
  QString step() const { return step_; }
  double progress() const;
  QString error() const { return error_; }

 public slots:
  void start(int device);
  void stop();

 signals:
  void changed();
  void finished();

 private:
  void line(const QByteArray& l);
  void ended(int code);
  QProcess* proc_ = nullptr;
  QVector<qint64> weights_;
  int device_ = 0, stepIndex_ = -1;
  qint64 base_ = 0, done_ = 0;
  bool finished_ = false;
  QString phase_ = QStringLiteral("idle"), step_, error_, lastError_;
};
