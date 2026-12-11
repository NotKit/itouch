// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The firmware from Apple's servers, as iDroid's FirmwareDownload.java: of the IPSW (a zip)
// only the members fwprep needs, read by byte range into firmware/NAME.part, resumed where it
// stopped, its CRC checked against the zip's, then renamed NAME.
#pragma once
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <thread>

#include "device.h"

class QNetworkAccessManager;
class QNetworkReply;

class FirmwareDownload : public QObject {
  Q_OBJECT
  // idle, connecting, downloading, waiting, verifying, paused, done, failed
  Q_PROPERTY(QString phase READ phase NOTIFY changed)
  Q_PROPERTY(double done READ done NOTIFY changed)
  Q_PROPERTY(double total READ total NOTIFY changed)
  Q_PROPERTY(double speed READ speed NOTIFY changed)
  Q_PROPERTY(int retryIn READ retryIn NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
  Q_PROPERTY(bool noSpace READ noSpace NOTIFY changed)
 public:
  explicit FirmwareDownload(QObject* parent = nullptr);
  ~FirmwareDownload() override;
  QString phase() const { return phase_; }
  double done() const { return double(done_); }
  double total() const { return double(total_); }
  double speed() const { return speed_; }
  int retryIn() const { return retryIn_; }
  QString error() const { return error_; }
  bool noSpace() const { return noSpace_; }

  // Whether every member of the device's firmware is whole in firmware/.
  static bool downloaded(const Device& d);
  // Bytes on the phone already, whole or in part.
  static qint64 have(const Device& d);
  static void remove(const Device& d);

 public slots:
  void start(int device);
  void stop();

 signals:
  void changed();
  void finished();  // every member whole and checked

 private:
  struct Member {
    quint16 method = 0;
    quint32 crc = 0;
    qint64 csize = 0, usize = 0, header = 0;
  };
  void setPhase(const QString& p);
  void fail(const QString& why, bool noSpace = false);
  void retryLater(const QString& why);
  QNetworkReply* get(qint64 from, qint64 to);
  void fetchRange(qint64 from, qint64 len, std::function<void(const QByteArray&)> then);
  void readCentralDirectory();
  bool parseCentralDirectory(const QByteArray& cd);
  void nextMember();
  void fetchMember(const QString& name, qint64 dataAt);
  void verify(const QString& name);

  QNetworkAccessManager* net_;
  QPointer<QNetworkReply> reply_;
  QFile part_;
  QTimer retryTimer_, speedTimer_;
  std::thread verifier_;
  Device device_;
  QHash<QString, Member> members_;
  qint64 archiveSize_ = 0, done_ = 0, total_ = 0, doneBefore_ = 0, speedMark_ = 0;
  QString phase_ = QStringLiteral("idle"), error_;
  double speed_ = 0;
  int retryIn_ = 0, wait_ = 2;
  bool noSpace_ = false, stopped_ = false;
};
