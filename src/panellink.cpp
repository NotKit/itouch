// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "panellink.h"

#include <QTcpSocket>
#include <QTimer>
#include <QtEndian>
#include <cstring>

namespace {
constexpr quint32 kNoPictures = 0x504e4449, kFrame = 0x42464449, kPower = 0x57504449, kTouch = 0x43544449, kKey = 0x594B4449,
                  kWheel = 0x52434449, kSensorRate = 0x52534449;

void put32(QByteArray& b, quint32 v) {
  char c[4];
  qToLittleEndian(v, c);
  b.append(c, 4);
}
void putF(QByteArray& b, float f) {
  quint32 v;
  std::memcpy(&v, &f, 4);
  put32(b, v);
}
}  // namespace

PanelLink::PanelLink(quint16 port) : port_(port) {}

void PanelLink::start() {
  sock_ = new QTcpSocket(this);
  retry_ = new QTimer(this);
  retry_->setSingleShot(true);
  retry_->setInterval(1000);
  connect(retry_, &QTimer::timeout, this, &PanelLink::connectNow);
  connect(sock_, &QTcpSocket::connected, this, [this] {
    sock_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    head_.clear();
    bodyHave_ = -1;
    connected_ = true;
    if (!hostPictures_) setHostPictures(false);
    emit connectedChanged(true);
  });
  connect(sock_, &QTcpSocket::readyRead, this, &PanelLink::onReadyRead);
  connect(sock_, &QTcpSocket::disconnected, this, &PanelLink::onGone);
  connect(sock_, &QAbstractSocket::errorOccurred, this,
          [this](QAbstractSocket::SocketError) { onGone(); });
  connectNow();
}

void PanelLink::connectNow() {
  if (sock_->state() != QAbstractSocket::UnconnectedState) sock_->abort();
  sock_->connectToHost(QStringLiteral("127.0.0.1"), port_);
}

void PanelLink::onGone() {
  if (connected_) {
    connected_ = false;
    emit connectedChanged(false);
  }
  if (!retry_->isActive()) retry_->start();
}

void PanelLink::onReadyRead() {
  for (;;) {
    if (bodyHave_ < 0) {
      QByteArray more = sock_->read(16 - head_.size());
      if (more.isEmpty()) return;
      head_ += more;
      if (head_.size() < 16) return;
      const char* p = head_.constData();
      quint32 magic = qFromLittleEndian<quint32>(p), a = qFromLittleEndian<quint32>(p + 4),
              b = qFromLittleEndian<quint32>(p + 8), c = qFromLittleEndian<quint32>(p + 12);
      head_.clear();
      if (magic == kPower) {
        emit powerChanged(a != 0);
      } else if (magic == kSensorRate) {
        // The motion sensors iOS wants: this client has none to give.
      } else if (magic == kFrame && a && b && a <= 8192 && b <= 8192) {
        w_ = a, h_ = b, seq_ = c;
        if (body_.size() != qsizetype(a) * b * 4) body_.resize(qsizetype(a) * b * 4);
        bodyHave_ = 0;
      } else {
        qWarning("ikpanel: unknown panel message %08x, reconnecting", magic);
        sock_->abort();
        onGone();
        return;
      }
    } else {
      qint64 n = sock_->read(body_.data() + bodyHave_, body_.size() - bodyHave_);
      if (n <= 0) return;
      bodyHave_ += n;
      if (bodyHave_ < body_.size()) continue;
      bodyHave_ = -1;
      // Hand the buffer over whole; the next frame gets a fresh one.
      QByteArray* owned = new QByteArray(std::move(body_));
      body_ = QByteArray();
      QImage img(reinterpret_cast<const uchar*>(owned->constData()), int(w_), int(h_), int(w_ * 4),
                 QImage::Format_RGBX8888, [](void* q) { delete static_cast<QByteArray*>(q); }, owned);
      {
        QMutexLocker l(&lock_);
        latest_ = img;
        latestSeq_ = seq_;
        size_ = QSize(int(w_), int(h_));
      }
      emit frameReady();
    }
  }
}

QImage PanelLink::takeFrame(quint32* seq) {
  QMutexLocker l(&lock_);
  QImage img = latest_;
  latest_ = QImage();
  if (seq) *seq = latestSeq_;
  return img;
}

QSize PanelLink::frameSize() const {
  QMutexLocker l(&lock_);
  return size_;
}

void PanelLink::write(const QByteArray& b) {
  if (connected_) sock_->write(b);
}

void PanelLink::sendTouch(int finger, int phase, float x, float y) {
  QByteArray b;
  put32(b, kTouch), put32(b, quint32(finger)), put32(b, quint32(phase)), putF(b, x), putF(b, y);
  write(b);
}

void PanelLink::sendKey(int usage, bool down) { sendHidKey(0x0C, usage, down); }

void PanelLink::sendHidKey(int page, int usage, bool down) {
  QByteArray b;
  put32(b, kKey), put32(b, quint32(page)), put32(b, quint32(usage)), put32(b, down ? 1 : 0), put32(b, 0);
  write(b);
}

void PanelLink::sendWheel(float dy, float dx) {
  QByteArray b;
  put32(b, kWheel), putF(b, dy), putF(b, dx), put32(b, 0), put32(b, 0);
  write(b);
}

void PanelLink::setHostPictures(bool take) {
  hostPictures_ = take;
  QByteArray b;
  put32(b, kNoPictures), put32(b, take ? 0 : 1), put32(b, 0), put32(b, 0), put32(b, 0);
  write(b);
}
