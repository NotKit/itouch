// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Client of ikernel's panel link (iDroid kernel/hostlink.h): frames in, touches and keys out.
// Lives on its own thread; the newest frame is handed over under a lock.
#pragma once
#include <QByteArray>
#include <QImage>
#include <QMutex>
#include <QObject>

class QTcpSocket;
class QTimer;

class PanelLink : public QObject {
  Q_OBJECT
 public:
  explicit PanelLink(quint16 port = 27042);
  QImage takeFrame(quint32* seq);  // the newest frame, null if none since the last take
  QSize frameSize() const;

 public slots:
  void start();
  void sendTouch(int finger, int phase, float x, float y);
  void sendKey(int usage, bool down);                // the consumer page: volume, power
  void sendHidKey(int page, int usage, bool down);   // any HID page (0x07: a keyboard's)
  void sendWheel(float dy, float dx);                // a scroll wheel's turn, notches * 3
  void setHostPictures(bool take);  // IDNP: whether to take pictures the display shows itself

 signals:
  void connectedChanged(bool connected);
  void powerChanged(bool on);
  void frameReady();

 private:
  void connectNow();
  void onReadyRead();
  void onGone();
  void write(const QByteArray& b);

  quint16 port_;
  QTcpSocket* sock_ = nullptr;
  QTimer* retry_ = nullptr;
  bool connected_ = false;
  bool hostPictures_ = true;
  // Parser: a 16-byte header, then (for a frame) w*h*4 bytes read straight into body_.
  QByteArray head_;
  QByteArray body_;
  qint64 bodyHave_ = -1;  // -1: reading a header
  quint32 w_ = 0, h_ = 0, seq_ = 0;

  mutable QMutex lock_;
  QImage latest_;
  quint32 latestSeq_ = 0;
  QSize size_{1170, 2532};
};
