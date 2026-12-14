// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "ipainstaller.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QUuid>
#include <fcntl.h>
#include <minizip/unzip.h>
#include <plist/plist.h>
#include <sys/stat.h>
#include <unistd.h>

#include "device.h"
#include "paths.h"

namespace {

const QRegularExpression kId(QStringLiteral("^[0-9]{8}-[0-9]{6}-[0-9]{3}-[0-9a-f-]{36}$"));
const QRegularExpression kStalePart(QStringLiteral("^[0-9]{8}-[0-9]{6}-[0-9]{3}(-[0-9a-f-]{36})?\\.part$"));

struct Job {
  QString id, name, stage = QStringLiteral("queued"), detail;
  qint64 bytes = 0;
  bool finished() const {
    static const QStringList done = {"installed", "restored", "failed", "invalid", "unpack_failed", "interrupted", "unknown"};
    return done.contains(stage);
  }
};

QString clean(QString s) {
  s.truncate(300);
  for (QChar& c : s)
    if (c.category() == QChar::Other_Control) c = QLatin1Char(' ');
  return s;
}

QString readSmall(const QString& path) {
  QFile f(path);
  if (QFileInfo(path).isSymLink() || !f.open(QIODevice::ReadOnly)) return QString();
  return QString::fromUtf8(f.read(4096));
}

// iDroid's InstallJobs: the job records iOS's daemon reads too, so the same files and format.
struct Store {
  QString inbox, jobs, results, transactions;
  explicit Store(const QString& home)
      : inbox(home + QStringLiteral("/root/private/var/mobile/Media/iDroidInbox")),
        jobs(home + QStringLiteral("/root/private/var/idroid/install-jobs")),
        results(inbox + QStringLiteral("/.results")),
        transactions(home + QStringLiteral("/root/private/var/mobile/Library/iDroidInstallTransactions")) {}

  bool save(Job& j, const QString& stage, const QString& detail = QString()) {
    QDir().mkpath(jobs);
    j.stage = stage;
    j.detail = clean(detail);
    const QString tmp = jobs + QLatin1Char('/') + j.id + QStringLiteral(".tmp");
    QFile::remove(tmp);
    QFile f(tmp);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    f.write((clean(j.name) + QLatin1Char('\n') + QString::number(j.bytes) + QLatin1Char('\n') + stage +
             QLatin1Char('\n') + j.detail).toUtf8());
    f.close();
    return ::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(jobs + QLatin1Char('/') + j.id).constData()) == 0;
  }

  // Handoff order: the daemon makes the transaction before it moves the inbox entry.
  bool published(const QString& id) const {
    return QFileInfo(inbox + QLatin1Char('/') + id).isDir() || QFileInfo(transactions + QLatin1Char('/') + id).isDir();
  }

  QList<Job> list() const {
    QList<Job> all;
    QStringList ids = QDir(jobs).entryList(QDir::Files);
    std::sort(ids.begin(), ids.end(), std::greater<QString>());
    for (const QString& id : ids) {
      if (!kId.match(id).hasMatch()) continue;
      const QStringList row = readSmall(jobs + QLatin1Char('/') + id).split(QLatin1Char('\n'));
      if (row.size() < 4) continue;
      Job j;
      j.id = id, j.name = row[0], j.bytes = row[1].toLongLong(), j.stage = row[2];
      j.detail = row.mid(3).join(QLatin1Char('\n'));
      if (j.stage == QLatin1String("waiting")) {
        const bool pending = QFileInfo(inbox + QLatin1Char('/') + id + QStringLiteral(".part")).isDir() || published(id);
        const QString receipt = readSmall(results + QLatin1Char('/') + id);
        const int nl = receipt.indexOf(QLatin1Char('\n'));
        if (nl > 0) j.stage = receipt.left(nl), j.detail = clean(receipt.mid(nl + 1));
        // The daemon writes the last receipt before it retires the entry.
        if (!pending && !j.finished()) j.stage = QStringLiteral("unknown");
      }
      all << j;
    }
    return all;
  }

  // Jobs cut short (the app closed while unpacking) end as interrupted; only the newest 32
  // finished ones are kept, and day-old staging dirs go.
  void recover() {
    int keep = 0;
    for (Job j : list()) {
      const QString part = inbox + QLatin1Char('/') + j.id + QStringLiteral(".part");
      if (j.stage == QLatin1String("queued") || j.stage == QLatin1String("unpacking") ||
          (j.stage == QLatin1String("waiting") && QFileInfo(part).isDir())) {
        if (published(j.id)) {
          save(j, QStringLiteral("waiting"));
        } else {
          QDir(part).removeRecursively();
          save(j, QStringLiteral("interrupted"));
        }
      }
      if (j.finished() && ++keep > 32 && !published(j.id)) {
        QFile::remove(jobs + QLatin1Char('/') + j.id);
        QFile::remove(results + QLatin1Char('/') + j.id);
      }
    }
    const QDateTime dayAgo = QDateTime::currentDateTime().addDays(-1);
    for (const QFileInfo& f : QDir(inbox).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
      if (kStalePart.match(f.fileName()).hasMatch() && f.lastModified() < dayAgo) QDir(f.filePath()).removeRecursively();
  }
};

QString newId() {
  static qint64 last = 0;
  last = qMax(QDateTime::currentMSecsSinceEpoch(), last + 1);  // a batch keeps its order
  return QDateTime::fromMSecsSinceEpoch(last).toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) + QLatin1Char('-') +
         QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString bytesText(qint64 b) {
  return b >= 1000000000 ? QStringLiteral("%1 GB").arg(b / 1e9, 0, 'f', 1) : QStringLiteral("%1 MB").arg(qMax<qint64>(1, b / 1000000));
}

// Where a member of the archive goes under staging, or empty for one that is not the app's:
// outside Payload/, or macOS's ._NAME (the daemon would count Payload/._X.app as a second app).
// A repacked IPA can begin names with ./; a name that leaves Payload/ fails the whole IPA.
QString payloadPath(const QString& staging, QString name, bool* bad) {
  while (name.startsWith(QLatin1String("./"))) name.remove(0, 2);
  if (!name.startsWith(QLatin1String("Payload/")) || name == QLatin1String("Payload/")) return QString();
  QString trimmed = name.endsWith(QLatin1Char('/')) ? name.chopped(1) : name;
  if (trimmed.section(QLatin1Char('/'), -1).startsWith(QLatin1String("._"))) return QString();
  const QString clean = QDir::cleanPath(name);
  if (!clean.startsWith(QLatin1String("Payload/")) || name.contains(QLatin1Char('\\'))) {
    *bad = true;
    return QString();
  }
  return staging + QLatin1Char('/') + clean;
}

// What idroid-installd would refuse, in its own words (the history maps them): one .app in
// Payload/, an Info.plist with a bundle id and an executable name, and that executable.
QString checkPayload(const QString& staging) {
  static const QString oneApp = QStringLiteral("The IPA file does not have one app in it.");
  static const QString badInfo = QStringLiteral("Its Info.plist cannot be read (it is not a property list).");
  const QStringList apps = QDir(staging + QStringLiteral("/Payload")).entryList({QStringLiteral("*.app")}, QDir::Dirs | QDir::NoDotAndDotDot);
  if (apps.size() != 1) return oneApp;
  const QString app = staging + QStringLiteral("/Payload/") + apps[0];
  QFile f(app + QStringLiteral("/Info.plist"));
  if (f.size() == 0 || f.size() > (16 << 20) || !f.open(QIODevice::ReadOnly)) return badInfo;
  const QByteArray data = f.readAll();
  plist_t root = nullptr;
  plist_from_memory(data.constData(), uint32_t(data.size()), &root, nullptr);
  if (!root || plist_get_node_type(root) != PLIST_DICT) {
    if (root) plist_free(root);
    return badInfo;
  }
  auto str = [root](const char* key) {
    plist_t n = plist_dict_get_item(root, key);
    if (!n || plist_get_node_type(n) != PLIST_STRING) return QString();
    char* v = nullptr;
    plist_get_string_val(n, &v);
    QString s = QString::fromUtf8(v);
    plist_mem_free(v);
    return s;
  };
  const QString bundle = str("CFBundleIdentifier"), exe = str("CFBundleExecutable");
  plist_free(root);
  if (bundle.isEmpty() || exe.isEmpty() || exe == QLatin1String(".") || exe == QLatin1String("..") || exe.contains(QLatin1Char('/')))
    return QStringLiteral("Its Info.plist has no bundle identifier or executable.");
  if (QFileInfo(app + QLatin1Char('/') + exe).size() <= 0) return QStringLiteral("Its executable is missing.");
  return QString();
}

// The archive's Payload/ into staging. Empty: done; else why not.
QString unpack(const QString& ipa, const QString& staging, Store& store, Job& job) {
  unzFile z = unzOpen64(QFile::encodeName(ipa).constData());
  if (!z) return QStringLiteral("%1 is not an IPA file (not a ZIP archive).").arg(job.name);
  struct Close { unzFile z; ~Close() { unzClose(z); } } close{z};

  // Room for all of it first, as iDroid's IpaSpace: with 64 MB to spare for iOS.
  qint64 need = 64 << 20;
  bool any = false, bad = false;
  char name[4096];
  unz_file_info64 info;
  for (int r = unzGoToFirstFile(z); r == UNZ_OK; r = unzGoToNextFile(z)) {
    if (unzGetCurrentFileInfo64(z, &info, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK) continue;
    if (!payloadPath(staging, QString::fromUtf8(name), &bad).isEmpty()) any = true, need += qint64(info.uncompressed_size);
  }
  if (bad) return QStringLiteral("Could not read %1. A name in it leaves Payload/.").arg(job.name);
  if (!any) return QStringLiteral("%1 has no app in it (no Payload folder).").arg(job.name);
  const qint64 free = QStorageInfo(staging).bytesAvailable();
  if (need > free) return QStringLiteral("Not enough storage: %1 needed, %2 free.").arg(bytesText(need), bytesText(free));

  QByteArray buf(1 << 16, Qt::Uninitialized);
  QElapsedTimer last;
  last.start();
  for (int r = unzGoToFirstFile(z); r == UNZ_OK; r = unzGoToNextFile(z)) {
    if (unzGetCurrentFileInfo64(z, &info, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK)
      return QStringLiteral("Could not read %1.").arg(job.name);
    const QString path = payloadPath(staging, QString::fromUtf8(name), &bad);
    if (path.isEmpty()) continue;
    if (QByteArray(name).endsWith('/')) {
      QDir().mkpath(path);
      continue;
    }
    QDir().mkpath(QFileInfo(path).path());
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || unzOpenCurrentFile(z) != UNZ_OK) return QStringLiteral("Could not read %1.").arg(job.name);
    int n;
    while ((n = unzReadCurrentFile(z, buf.data(), unsigned(buf.size()))) > 0) {
      if (out.write(buf.constData(), n) != n) {
        unzCloseCurrentFile(z);
        return QStringLiteral("Storage filled up while unpacking the IPA. Free space and try again.");
      }
      job.bytes += n;
      if (last.elapsed() >= 350) store.save(job, QStringLiteral("unpacking")), last.restart();
    }
    if (unzCloseCurrentFile(z) != UNZ_OK || n < 0) return QStringLiteral("Could not read %1. It is damaged.").arg(job.name);
    // Unix modes where the archive has them (made by Unix: the upper byte of version_made_by).
    const mode_t mode = mode_t(info.external_fa >> 16) & 0777;
    if ((info.version >> 8) == 3 && mode) ::chmod(QFile::encodeName(path).constData(), mode | 0600);
  }
  return QString();
}

// A byte into the daemon's FIFO; nothing when no one reads it (iOS is not running: the daemon
// looks into the inbox when it starts).
void wake(const QString& fifo) {
  const int fd = ::open(QFile::encodeName(fifo).constData(), O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return;
  struct stat st {};
  if (fstat(fd, &st) == 0 && S_ISFIFO(st.st_mode)) (void)!::write(fd, "\n", 1);
  ::close(fd);
}

void installOne(Store& store, const QString& file, const QString& displayName) {
  Job job;
  job.id = newId();
  job.name = displayName;
  if (!store.save(job, QStringLiteral("queued"))) return;
  QDir().mkpath(store.inbox);
  const QString part = store.inbox + QLatin1Char('/') + job.id + QStringLiteral(".part");
  store.save(job, QStringLiteral("unpacking"));
  QString failure = QDir().mkdir(part) ? unpack(file, part, store, job) : QStringLiteral("Could not read %1.").arg(job.name);
  if (failure.isEmpty()) failure = checkPayload(part);
  if (failure.isEmpty()) {
    // Waiting first, then the whole dir appears: the daemon may answer at once.
    store.save(job, QStringLiteral("waiting"));
    if (QDir().rename(part, store.inbox + QLatin1Char('/') + job.id)) return wake(store.inbox + QStringLiteral("/.wake"));
    failure = QStringLiteral("Could not read %1.").arg(job.name);
  }
  QDir(part).removeRecursively();  // space first: the record may not fit otherwise
  store.save(job, QStringLiteral("unpack_failed"), failure);
}

}  // namespace

IpaInstaller::IpaInstaller(QObject* parent) : QObject(parent) {
  worker_ = new QObject;
  worker_->moveToThread(&thread_);
  connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
  thread_.start();
  const QString home = paths::home(devices()[paths::currentDevice()]);
  QMetaObject::invokeMethod(worker_, [this, home] {
    Store(home).recover();
    QMetaObject::invokeMethod(this, &IpaInstaller::refresh, Qt::QueuedConnection);
  });
}

IpaInstaller::~IpaInstaller() {
  thread_.quit();
  thread_.wait();
}

void IpaInstaller::install(const QList<QUrl>& files) {
  const Device& d = devices()[paths::currentDevice()];
  // The device is fixed when the files are chosen: a switch meanwhile does not move them.
  const QString home = paths::home(d);
  if (!d.ios() || !QFile::exists(paths::root(d) + QStringLiteral("/sbin/launchd")))
    return emit message(tr("Apps are installed on the iPhone or the iPad: switch to one in Settings first."));
  const QString incoming = paths::data() + QStringLiteral("/HubIncoming");
  QMetaObject::invokeMethod(worker_, [this, home, files, incoming] {
    Store store(home);
    store.recover();
    for (const QUrl& u : files) {
      const QString file = u.toLocalFile();
      installOne(store, file, QFileInfo(file).fileName());
      // Content Hub's copy is ours to remove (its dir too, once empty).
      if (file.startsWith(incoming + QLatin1Char('/'))) {
        QFile::remove(file);
        QDir().rmdir(QFileInfo(file).path());
      }
      QMetaObject::invokeMethod(this, &IpaInstaller::refresh, Qt::QueuedConnection);
    }
    store.recover();
    QMetaObject::invokeMethod(this, &IpaInstaller::refresh, Qt::QueuedConnection);
  });
  refresh();
}

void IpaInstaller::refresh() {
  QVariantList l;
  for (const Job& j : Store(paths::home(devices()[paths::currentDevice()])).list()) {
    const QDateTime t = QDateTime::fromString(j.id.left(19), QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    l << QVariantMap{{QStringLiteral("id"), j.id},         {QStringLiteral("name"), j.name},
                     {QStringLiteral("stage"), j.stage},   {QStringLiteral("detail"), j.detail},
                     {QStringLiteral("bytes"), double(j.bytes)}, {QStringLiteral("time"), t},
                     {QStringLiteral("finished"), j.finished()}};
  }
  if (l != jobs_) {
    jobs_ = l;
    emit jobsChanged();
  }
}
