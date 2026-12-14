// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// IPA files into iOS, as iDroid's Installer, InstallJobs and IpaPayload: an IPA's Payload/ is
// unpacked into iOS's inbox (private/var/mobile/Media/iDroidInbox/ID, written as ID.part), and
// a byte into the FIFO .wake there wakes idroid-installd, which installs it. Each job has a
// record in private/var/idroid/install-jobs; the daemon's receipt in the inbox's .results.
#pragma once
#include <QObject>
#include <QThread>
#include <QUrl>
#include <QVariantList>

class IpaInstaller : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList jobs READ jobs NOTIFY jobsChanged)
 public:
  explicit IpaInstaller(QObject* parent = nullptr);
  ~IpaInstaller() override;
  QVariantList jobs() const { return jobs_; }

 public slots:
  // Files from Content Hub: unpacked one after another on the worker, then deleted.
  void install(const QList<QUrl>& files);
  void refresh();

 signals:
  void jobsChanged();
  void message(const QString& text);

 private:
  QThread thread_;
  QObject* worker_ = nullptr;
  QVariantList jobs_;
};
