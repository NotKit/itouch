// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// What the setup guide checks and remembers, as iDroid's Setup.java and SettingsActivity:
// whether this phone can run iOS, which device it is, whether its system is there, and the
// settings boot.sh reads (files in the data dir).
#pragma once
#include <QObject>
#include <QVariantList>

class Setup : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
  Q_PROPERTY(int device READ device WRITE setDevice NOTIFY changed)
  Q_PROPERTY(bool hasSystem READ hasSystem NOTIFY changed)
  Q_PROPERTY(bool tv READ tv NOTIFY changed)  // touches are its remote's keys
  Q_PROPERTY(bool ios READ ios NOTIFY changed)  // the device takes apps (IPAs)
  Q_PROPERTY(bool downloaded READ downloaded NOTIFY changed)
  Q_PROPERTY(double freeBytes READ freeBytes NOTIFY changed)
  Q_PROPERTY(double neededBytes READ neededBytes NOTIFY changed)
  Q_PROPERTY(bool storageOk READ storageOk NOTIFY changed)
  Q_PROPERTY(QString cpuMissing READ cpuMissing CONSTANT)  // empty: every feature ikernel needs
  Q_PROPERTY(bool kernelOk READ kernelOk CONSTANT)
  Q_PROPERTY(QString kernelRelease READ kernelRelease CONSTANT)
  Q_PROPERTY(bool kernelUntested READ kernelUntested CONSTANT)  // older than iDroid allows
  Q_PROPERTY(double memoryBytes READ memoryBytes CONSTANT)
  Q_PROPERTY(bool gpuDevice READ gpuDevice CONSTANT)  // Adreno (Turnip) or Mali (PanVK)
  Q_PROPERTY(QString gpuName READ gpuName CONSTANT)
  Q_PROPERTY(bool gpu READ gpu WRITE setGpu NOTIFY changed)
  Q_PROPERTY(bool zeroCopy READ zeroCopy WRITE setZeroCopy NOTIFY changed)
  Q_PROPERTY(QString dataDir READ dataDir CONSTANT)
  Q_PROPERTY(QString version READ version CONSTANT)
 public:
  explicit Setup(QObject* parent = nullptr);
  QVariantList devices() const;
  int device() const { return device_; }
  void setDevice(int d);
  bool hasSystem() const { return installed(device_); }
  bool tv() const;
  bool ios() const;
  Q_INVOKABLE bool installed(int d) const;
  bool downloaded() const;
  double freeBytes() const;
  double neededBytes() const;
  bool storageOk() const;
  QString cpuMissing() const { return cpuMissing_; }
  bool kernelOk() const { return kernelOk_; }
  QString kernelRelease() const { return kernelRelease_; }
  bool kernelUntested() const { return kernelUntested_; }
  double memoryBytes() const { return memory_; }
  bool gpuDevice() const;
  QString gpuName() const;
  bool gpu() const;
  void setGpu(bool on);
  bool zeroCopy() const;
  void setZeroCopy(bool on);
  QString dataDir() const;
  QString version() const;

 public slots:
  void refresh() { emit changed(); }
  void deleteFirmware();
  void deleteSystem() { deleteSystemOf(device_); }
  void deleteSystemOf(int d);

 signals:
  void changed();

 private:
  void moveSingleRoot();
  bool flag(const char* name) const;
  void setFlag(const char* name, bool present);
  int device_ = 0;
  QString cpuMissing_, kernelRelease_;
  bool kernelOk_ = true, kernelUntested_ = false;
  double memory_ = 0;
};
