// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "firmwareinstall.h"

#include <QDir>

#include "device.h"
#include "paths.h"

static const char* const kSteps[] = {"system", "cryptex", "cache", "registry", "data"};

double FirmwareInstall::progress() const {
  qint64 total = 0;
  for (qint64 w : weights_) total += w;
  return phase_ == QLatin1String("done") ? 1.0 : total > 0 ? qBound(0.0, double(done_) / double(total), 1.0) : 0.0;
}

void FirmwareInstall::start(int device) {
  if (proc_ || device < 0 || device >= devices().size()) return;
  const Device& d = devices()[device];
  weights_ = d.installWeights;
  stepIndex_ = -1;
  base_ = done_ = 0;
  finished_ = false;
  error_.clear();
  lastError_.clear();
  step_.clear();
  device_ = device;
  const QString home = paths::home(d), staging = home + QStringLiteral("/root.new");
  QDir().mkpath(home);
  QDir(staging).removeRecursively();  // a stopped install starts over

  proc_ = new QProcess(this);
  proc_->setWorkingDirectory(home);
  proc_->setStandardErrorFile(home + QStringLiteral("/fwprep.log"));
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert(QStringLiteral("FWPREP_DROP_IMAGES"), QStringLiteral("1"));
  proc_->setProcessEnvironment(env);
  connect(proc_, &QProcess::readyReadStandardOutput, this, [this] {
    while (proc_->canReadLine()) line(proc_->readLine().trimmed());
  });
  connect(proc_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
          [this](int code, QProcess::ExitStatus) { ended(code); });
  phase_ = QStringLiteral("running");
  emit changed();
  proc_->start(paths::app() + QStringLiteral("/bin/fwprep"),
               {QStringLiteral("install"), QStringLiteral("-firmware"), paths::firmware(d), QStringLiteral("-root"),
                staging, QStringLiteral("-ikernel"), paths::app() + QStringLiteral("/bin/ikernel"),
                QStringLiteral("-device"), d.model});
}

void FirmwareInstall::stop() {
  if (proc_) proc_->kill();
}

void FirmwareInstall::line(const QByteArray& l) {
  const QList<QByteArray> w = l.split(' ');
  if (w.isEmpty()) return;
  if (w[0] == "step" && w.size() > 1) {
    if (stepIndex_ >= 0 && stepIndex_ < weights_.size()) base_ += weights_[stepIndex_];
    stepIndex_ = -1;
    for (int i = 0; i < 5; i++)
      if (w[1] == kSteps[i]) stepIndex_ = i;
    if (w[1] == "done") finished_ = true;
    step_ = QString::fromUtf8(w[1]);
    done_ = base_;
  } else if (w[0] == "progress" && w.size() > 2 && stepIndex_ >= 0 && stepIndex_ < weights_.size()) {
    const qint64 a = w[1].toLongLong(), t = w[2].toLongLong(), weight = weights_[stepIndex_];
    // Unpacking reports bytes written (and files); the others "n of t".
    const qint64 part = stepIndex_ <= 1 ? qMin(a, weight) : t > 0 ? qint64(double(weight) * double(a) / double(t)) : 0;
    done_ = base_ + part;
  } else if (w[0] == "error") {
    lastError_ = QString::fromUtf8(l.mid(6));
  }
  emit changed();
}

void FirmwareInstall::ended(int code) {
  proc_->deleteLater();
  proc_ = nullptr;
  const Device& d = devices()[device_];
  const QString staging = paths::home(d) + QStringLiteral("/root.new"), root = paths::root(d);
  if (code != 0 || !finished_) {
    error_ = !lastError_.isEmpty() ? lastError_ : tr("fwprep stopped (%1); see fwprep.log").arg(code);
    phase_ = QStringLiteral("failed");
    return emit changed();
  }
  QDir(root).removeRecursively();
  if (!QDir().rename(staging, root)) {
    error_ = tr("Cannot rename %1").arg(staging);
    phase_ = QStringLiteral("failed");
    return emit changed();
  }
  QDir(paths::firmware(d)).removeRecursively();  // what is left of the images
  phase_ = QStringLiteral("done");
  emit changed();
  emit finished();
}
