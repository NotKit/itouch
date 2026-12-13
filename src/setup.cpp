// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "setup.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStorageInfo>
#include <QRegularExpression>
#include <sys/prctl.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>

#include "device.h"
#include "firmwaredownload.h"
#include "paths.h"

#ifndef PR_PAC_SET_ENABLED_KEYS
#define PR_PAC_SET_ENABLED_KEYS 60
#endif

Setup::Setup(QObject* parent) : QObject(parent) {
  // The processor features ikernel needs (iDroid's README): LSE atomics; the rest it emulates.
  int pauth = -1;  // whether it has pointer authentication; -1: unknown
  QFile cpu(QStringLiteral("/proc/cpuinfo"));
  if (cpu.open(QIODevice::ReadOnly)) {
    const QString all = QString::fromLatin1(cpu.readAll());
    for (const QString& l : all.split(QLatin1Char('\n'))) {
      if (!l.startsWith(QLatin1String("Features"))) continue;
      const QStringList f = l.section(QLatin1Char(':'), 1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
      if (!f.contains(QStringLiteral("atomics"))) cpuMissing_ = QStringLiteral("atomics");
      pauth = f.contains(QStringLiteral("paca")) ? 1 : 0;
      break;
    }
  }
  // Pointer authentication's keys go off for iOS's code: PR_PAC_SET_ENABLED_KEYS (Linux 5.13,
  // or a backport). Asked to change no key, it only says whether it is there. Without PAuth
  // ikernel needs nothing newer than 5.4 (pidfd_getfd and MADV_POPULATE_WRITE have fallbacks).
  utsname u{};
  uname(&u);
  kernelRelease_ = QString::fromLatin1(u.release);
  const QStringList v = kernelRelease_.split(QRegularExpression(QStringLiteral("[.-]")));
  const int major = v.value(0).toInt(), minor = v.value(1).toInt();
  const auto atLeast = [&](int mj, int mn) { return major > mj || (major == mj && minor >= mn); };
  if (prctl(PR_PAC_SET_ENABLED_KEYS, 0, 0, 0, 0) != 0) {
    if (pauth == 1) kernelOk_ = false;
    else if (pauth == -1) kernelOk_ = atLeast(5, 13);
  }
  kernelUntested_ = kernelOk_ && !atLeast(5, 10);  // iDroid's guide stops at 5.10
  struct sysinfo si{};
  if (sysinfo(&si) == 0) memory_ = double(si.totalram) * si.mem_unit;
  QFile choice(paths::data() + QStringLiteral("/device"));
  if (choice.open(QIODevice::ReadOnly)) {
    const QString m = QString::fromUtf8(choice.readAll()).trimmed();
    for (int i = 0; i < ::devices().size(); i++)
      if (::devices()[i].model == m) device_ = i;
  }
}

QVariantList Setup::devices() const {
  QVariantList l;
  for (const Device& d : ::devices())
    l << QVariantMap{{QStringLiteral("model"), d.model},     {QStringLiteral("name"), d.name},
                     {QStringLiteral("system"), d.system},   {QStringLiteral("version"), d.version},
                     {QStringLiteral("build"), d.build},     {QStringLiteral("download"), double(d.downloadSize)},
                     {QStringLiteral("needed"), double(d.storageNeeded)}};
  return l;
}

void Setup::setDevice(int d) {
  if (d < 0 || d >= ::devices().size() || d == device_) return;
  device_ = d;
  QFile f(paths::data() + QStringLiteral("/device"));
  if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(::devices()[d].model.toUtf8());
  emit changed();
}

bool Setup::hasSystem() const { return QFile::exists(paths::root() + QStringLiteral("/sbin/launchd")); }
bool Setup::downloaded() const { return FirmwareDownload::downloaded(::devices()[device_]); }

double Setup::freeBytes() const { return double(QStorageInfo(paths::data()).bytesAvailable()); }

// The device's need less what of the download is here already.
double Setup::neededBytes() const {
  const Device& d = ::devices()[device_];
  return double(d.storageNeeded - qMin(FirmwareDownload::have(d), d.downloadSize));
}

bool Setup::storageOk() const {
  return hasSystem() || freeBytes() >= neededBytes() || flag("setup-ignore-space");
}

bool Setup::gpuDevice() const { return !gpuName().isEmpty(); }

// What ios-run.sh draws with: the same checks.
QString Setup::gpuName() const {
  if (QFile::exists(QStringLiteral("/dev/kgsl-3d0"))) return QStringLiteral("Turnip on the Adreno");
  if (QFile::exists(QStringLiteral("/dev/mali0"))) return QStringLiteral("PanVK on the Mali");
  return QString();
}

bool Setup::flag(const char* name) const { return QFile::exists(paths::data() + QLatin1Char('/') + QLatin1String(name)); }

void Setup::setFlag(const char* name, bool present) {
  const QString p = paths::data() + QLatin1Char('/') + QLatin1String(name);
  if (present) QFile(p).open(QIODevice::WriteOnly);
  else QFile::remove(p);
  emit changed();
}

bool Setup::gpu() const { return !flag("no-gpu"); }
void Setup::setGpu(bool on) { setFlag("no-gpu", !on); }
bool Setup::zeroCopy() const { return !flag("no-zero-copy"); }
void Setup::setZeroCopy(bool on) { setFlag("no-zero-copy", !on); }
QString Setup::dataDir() const { return paths::data(); }
QString Setup::version() const { return QCoreApplication::applicationVersion(); }

void Setup::deleteFirmware() {
  for (const Device& d : ::devices()) FirmwareDownload::remove(d);
  emit changed();
}

void Setup::deleteSystem() {
  QDir(paths::root()).removeRecursively();
  QDir(paths::data() + QStringLiteral("/root.new")).removeRecursively();
  emit changed();
}
