// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "firmwaredownload.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QtEndian>
#include <zlib.h>

#include "paths.h"

namespace {

QString fileFor(const Device& d, const QString& member) {
  return paths::firmware(d) + QLatin1Char('/') + member.section(QLatin1Char('/'), -1);
}
QString partFor(const Device& d, const QString& member) { return fileFor(d, member) + QStringLiteral(".part"); }

template <typename T>
T le(const QByteArray& b, int at) {
  return qFromLittleEndian<T>(reinterpret_cast<const uchar*>(b.constData()) + at);
}

}  // namespace

FirmwareDownload::FirmwareDownload(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {
  net_->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
  retryTimer_.setInterval(1000);
  connect(&retryTimer_, &QTimer::timeout, this, [this] {
    if (--retryIn_ > 0) return emit changed();
    retryTimer_.stop();
    readCentralDirectory();
  });
  speedTimer_.setInterval(1000);
  connect(&speedTimer_, &QTimer::timeout, this, [this] {
    const double now = double(done_ - speedMark_);
    speed_ = speed_ == 0 ? now : 0.7 * speed_ + 0.3 * now;
    speedMark_ = done_;
    emit changed();
  });
}

FirmwareDownload::~FirmwareDownload() {
  stopped_ = true;
  if (reply_) reply_->abort();
  if (verifier_.joinable()) verifier_.join();
}

bool FirmwareDownload::downloaded(const Device& d) {
  for (const QString& m : d.members)
    if (!QFileInfo::exists(fileFor(d, m))) return false;
  return true;
}

qint64 FirmwareDownload::have(const Device& d) {
  qint64 n = 0;
  for (const QString& m : d.members) {
    QFileInfo whole(fileFor(d, m)), part(partFor(d, m));
    n += whole.exists() ? whole.size() : part.exists() ? part.size() : 0;
  }
  return n;
}

void FirmwareDownload::remove(const Device& d) {
  for (const QString& m : d.members) {
    QFile::remove(fileFor(d, m));
    QFile::remove(partFor(d, m));
  }
}

void FirmwareDownload::setPhase(const QString& p) {
  phase_ = p;
  if (p == QLatin1String("downloading")) {
    if (!speedTimer_.isActive()) speedMark_ = done_, speedTimer_.start();
  } else {
    speedTimer_.stop();
    speed_ = 0;
  }
  emit changed();
}

void FirmwareDownload::fail(const QString& why, bool noSpace) {
  part_.close();
  error_ = why;
  noSpace_ = noSpace;
  setPhase(QStringLiteral("failed"));
}

// The network, most likely: again after a while that grows to half a minute.
void FirmwareDownload::retryLater(const QString& why) {
  part_.close();
  if (stopped_) return setPhase(QStringLiteral("paused"));
  qWarning("firmware download: %s; again in %d s", qPrintable(why), wait_);
  error_ = why;
  retryIn_ = wait_;
  wait_ = qMin(wait_ * 2, 30);
  setPhase(QStringLiteral("waiting"));
  retryTimer_.start();
}

void FirmwareDownload::start(int device) {
  if (phase_ == QLatin1String("connecting") || phase_ == QLatin1String("downloading") ||
      phase_ == QLatin1String("verifying"))
    return;
  if (device < 0 || device >= devices().size()) return;
  device_ = devices()[device];
  QDir().mkpath(paths::firmware(device_));
  stopped_ = false;
  error_.clear();
  noSpace_ = false;
  wait_ = 2;
  total_ = device_.downloadSize;
  done_ = have(device_);
  readCentralDirectory();
}

void FirmwareDownload::stop() {
  stopped_ = true;
  retryTimer_.stop();
  if (reply_) reply_->abort();
  if (phase_ != QLatin1String("verifying")) setPhase(QStringLiteral("paused"));
}

QNetworkReply* FirmwareDownload::get(qint64 from, qint64 to) {
  QNetworkRequest r{QUrl(device_.ipswUrl)};
  r.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(from) + '-' + QByteArray::number(to));
  r.setRawHeader("User-Agent", "iTouch");
  // A connection that went quiet (the app suspended, the network changed) fails into a retry.
  r.setTransferTimeout(30000);
  reply_ = net_->get(r);
  return reply_;
}

// A small range, whole in memory: the archive's tail, its central directory, a local header.
void FirmwareDownload::fetchRange(qint64 from, qint64 len, std::function<void(const QByteArray&)> then) {
  QNetworkReply* r = get(from, from + len - 1);
  connect(r, &QNetworkReply::finished, this, [this, r, len, then] {
    r->deleteLater();
    if (stopped_) return setPhase(QStringLiteral("paused"));
    if (r->error() != QNetworkReply::NoError) return retryLater(r->errorString());
    if (r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 206)
      return fail(tr("Apple's server answered without a byte range"));
    const QByteArray b = r->readAll();
    if (b.size() != len) return retryLater(QStringLiteral("short read"));
    then(b);
  });
}

void FirmwareDownload::readCentralDirectory() {
  setPhase(QStringLiteral("connecting"));
  if (!members_.isEmpty() && archiveSize_) return nextMember();
  QNetworkRequest head{QUrl(device_.ipswUrl)};
  head.setRawHeader("User-Agent", "iTouch");
  head.setTransferTimeout(30000);
  reply_ = net_->head(head);
  QNetworkReply* r = reply_;
  connect(r, &QNetworkReply::finished, this, [this, r] {
    r->deleteLater();
    if (stopped_) return setPhase(QStringLiteral("paused"));
    if (r->error() != QNetworkReply::NoError) return retryLater(r->errorString());
    archiveSize_ = r->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    if (archiveSize_ < 65536) return fail(tr("The firmware is not on Apple's server any more"));
    if (device_.ota()) {
      // The whole file is the one member. No CRC of it: fwprep checks its HMACs as it unpacks.
      if (archiveSize_ != device_.downloadSize) return fail(tr("The firmware on Apple's server has changed"));
      Member m;
      m.csize = m.usize = total_ = archiveSize_;
      members_ = {{device_.members[0], m}};
      return nextMember();
    }
    fetchRange(archiveSize_ - 65536, 65536, [this](const QByteArray& tail) {
      const int e = tail.lastIndexOf(QByteArray("PK\x05\x06", 4));
      if (e < 0) return fail(tr("The firmware archive has no directory"));
      qint64 cdSize = le<quint32>(tail, e + 12), cdOff = le<quint32>(tail, e + 16);
      auto withDirectory = [this](qint64 off, qint64 size) {
        fetchRange(off, size, [this](const QByteArray& cd) {
          if (!parseCentralDirectory(cd)) return;
          nextMember();
        });
      };
      const int l = tail.lastIndexOf(QByteArray("PK\x06\x07", 4));  // zip64 locator
      if (l < 0) return withDirectory(cdOff, cdSize);
      fetchRange(le<quint64>(tail, l + 8), 56, [withDirectory](const QByteArray& rec) {
        withDirectory(le<quint64>(rec, 48), le<quint64>(rec, 40));
      });
    });
  });
}

bool FirmwareDownload::parseCentralDirectory(const QByteArray& cd) {
  members_.clear();
  int p = 0;
  while (p + 46 <= cd.size() && le<quint32>(cd, p) == 0x02014b50) {
    Member m;
    m.method = le<quint16>(cd, p + 10);
    m.crc = le<quint32>(cd, p + 16);
    m.csize = le<quint32>(cd, p + 20);
    m.usize = le<quint32>(cd, p + 24);
    const int nl = le<quint16>(cd, p + 28), xl = le<quint16>(cd, p + 30), cl = le<quint16>(cd, p + 32);
    m.header = le<quint32>(cd, p + 42);
    if (p + 46 + nl + xl + cl > cd.size()) break;
    const QString name = QString::fromUtf8(cd.mid(p + 46, nl));
    // Zip64's sizes and offset, those the record has as 0xFFFFFFFF, in that order.
    for (int q = p + 46 + nl, end = q + xl; q + 4 <= end;) {
      const int tag = le<quint16>(cd, q), len = le<quint16>(cd, q + 2);
      if (tag == 1) {
        int k = q + 4;
        if (m.usize == 0xFFFFFFFF) m.usize = le<quint64>(cd, k), k += 8;
        if (m.csize == 0xFFFFFFFF) m.csize = le<quint64>(cd, k), k += 8;
        if (m.header == 0xFFFFFFFF) m.header = le<quint64>(cd, k), k += 8;
      }
      q += 4 + len;
    }
    members_.insert(name, m);
    p += 46 + nl + xl + cl;
  }
  total_ = 0;
  for (const QString& n : device_.members) {
    if (!members_.contains(n)) {
      fail(tr("The firmware archive lacks %1").arg(n));
      return false;
    }
    total_ += members_[n].method == 0 ? members_[n].csize : members_[n].usize;
  }
  return true;
}

void FirmwareDownload::nextMember() {
  for (const QString& name : device_.members) {
    if (QFileInfo::exists(fileFor(device_, name))) continue;
    const Member m = members_.value(name);
    if (device_.ota()) return fetchMember(name, 0);
    fetchRange(m.header, 30, [this, name](const QByteArray& lh) {
      if (le<quint32>(lh, 0) != 0x04034b50) return fail(tr("A broken member in the firmware archive"));
      const Member& m = members_[name];
      fetchMember(name, m.header + 30 + le<quint16>(lh, 26) + le<quint16>(lh, 28));
    });
    return;
  }
  done_ = total_;
  setPhase(QStringLiteral("done"));
  emit finished();
}

void FirmwareDownload::fetchMember(const QString& name, qint64 dataAt) {
  const Member m = members_.value(name);
  part_.setFileName(partFor(device_, name));
  if (!part_.open(QIODevice::Append)) return fail(part_.errorString());
  const qint64 have = part_.size();
  if (have >= m.csize) {
    part_.close();
    return verify(name);
  }
  setPhase(QStringLiteral("downloading"));
  QNetworkReply* r = get(dataAt + have, dataAt + m.csize - 1);
  r->setReadBufferSize(4 << 20);
  connect(r, &QNetworkReply::readyRead, this, [this, r] {
    if (r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 206) return r->abort();
    const QByteArray b = r->readAll();
    if (part_.write(b) != b.size()) {
      const bool full = part_.error() == QFileDevice::ResourceError;
      fail(full ? tr("The phone's storage is full") : part_.errorString(), full);
      return r->abort();
    }
    done_ += b.size();
    wait_ = 2;
  });
  connect(r, &QNetworkReply::finished, this, [this, r, name] {
    r->deleteLater();
    if (phase_ == QLatin1String("failed")) return;
    part_.close();
    if (stopped_) return setPhase(QStringLiteral("paused"));
    if (r->error() != QNetworkReply::NoError) return retryLater(r->errorString());
    if (QFileInfo(partFor(device_, name)).size() < members_.value(name).csize) return retryLater(QStringLiteral("cut short"));
    verify(name);
  });
}

// Off the UI's thread: gigabytes to read, maybe to inflate.
void FirmwareDownload::verify(const QString& name) {
  if (device_.ota()) {
    if (!QFile::rename(partFor(device_, name), fileFor(device_, name))) return fail(QStringLiteral("rename"));
    return nextMember();
  }
  setPhase(QStringLiteral("verifying"));
  if (verifier_.joinable()) verifier_.join();
  const Member m = members_.value(name);
  const QString part = partFor(device_, name), whole = fileFor(device_, name);
  verifier_ = std::thread([this, m, part, whole] {
    QString err;
    QFile in(part);
    uLong crc = crc32(0, nullptr, 0);
    if (!in.open(QIODevice::ReadOnly)) {
      err = in.errorString();
    } else if (m.method == 0) {
      QByteArray buf(16 << 20, Qt::Uninitialized);
      for (qint64 n; (n = in.read(buf.data(), buf.size())) > 0;)
        crc = crc32(crc, reinterpret_cast<const Bytef*>(buf.constData()), uInt(n));
      in.close();
      if (crc != m.crc) err = QStringLiteral("CRC");
      else if (!QFile::rename(part, whole)) err = QStringLiteral("rename");
    } else if (m.method == 8) {
      QFile out(whole + QStringLiteral(".inflate"));
      z_stream z{};
      if (!out.open(QIODevice::WriteOnly) || inflateInit2(&z, -15) != Z_OK) {
        err = out.errorString();
      } else {
        QByteArray src(1 << 20, Qt::Uninitialized), dst(4 << 20, Qt::Uninitialized);
        int rc = Z_OK;
        for (qint64 n; rc != Z_STREAM_END && (n = in.read(src.data(), src.size())) > 0;) {
          z.next_in = reinterpret_cast<Bytef*>(src.data());
          z.avail_in = uInt(n);
          do {
            z.next_out = reinterpret_cast<Bytef*>(dst.data());
            z.avail_out = uInt(dst.size());
            rc = inflate(&z, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END) break;
            const int got = dst.size() - int(z.avail_out);
            crc = crc32(crc, reinterpret_cast<const Bytef*>(dst.constData()), uInt(got));
            out.write(dst.constData(), got);
          } while (z.avail_out == 0 && rc != Z_STREAM_END);
          if (rc != Z_OK && rc != Z_STREAM_END) break;
        }
        inflateEnd(&z);
        out.close();
        in.close();
        if (rc != Z_STREAM_END || crc != m.crc) {
          err = QStringLiteral("CRC");
          out.remove();
        } else if (!out.rename(whole)) {
          err = QStringLiteral("rename");
        } else {
          QFile::remove(part);
        }
      }
    } else {
      err = QStringLiteral("compression method %1").arg(m.method);
    }
    QMetaObject::invokeMethod(this, [this, err, part] {
      if (err == QLatin1String("CRC")) {
        // A bad copy: from the start, once more.
        QFile::remove(part);
        done_ = have(device_);
        return retryLater(tr("The download was damaged; starting it again"));
      }
      if (!err.isEmpty()) return fail(err);
      if (stopped_) return setPhase(QStringLiteral("paused"));
      nextMember();
    }, Qt::QueuedConnection);
  });
}
