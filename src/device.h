// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The devices iOS can be, as iDroid's Device.java has them: one firmware build each, of which
// only the members fwprep needs are downloaded (the device tree first).
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

struct Device {
  QString model, name, system, version, build;
  QString ipswUrl;
  QStringList members;
  // fwprep's steps (system, cryptex, cache, registry, data) weighted by what they write.
  QVector<qint64> installWeights;
  // Free space the download and install need at the most at once, with FWPREP_DROP_IMAGES
  // (each image goes once unpacked). iDroid's Android figure, without that, is 50 / 24 GB.
  qint64 storageNeeded;
  qint64 downloadSize;  // the members' sizes in the archive, for the guide before it asks
};

inline const QVector<Device>& devices() {
  static const QVector<Device> all = {
      {"iPhone14,7", "iPhone 14", "iOS", "27.2.1", "24B156",
       "https://updates.cdn-apple.com/2026FallFCS/c88fcdd7-5c0b-4f57-81f3-42fc081327fc/"
       "iPhone14,7_27.2.1_24B156_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.d27ap.im4p", "141-09773-235.dmg.aea", "141-10327-223.dmg.aea"},
       {14'487'942'246LL, 7'641'786'443LL, 1'500'000'000LL, 10'000'000LL, 300'000'000LL},
       34'000'000'000LL, 51588LL + 2415919104LL + 8388608000LL},
      {"Watch7,1", "Apple Watch Series 9", "watchOS", "27.2", "24S118",
       "https://updates.cdn-apple.com/2026FallFCS/fullrestores/142-48899/8300757E-0764-4393-ACB8-F3B486BF7D19/"
       "Watch7,1_27.2_24S118_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.n207sap.im4p", "141-08453-168.dmg.aea"},
       {11'201'016'522LL, 0, 1'200'000'000LL, 10'000'000LL, 300'000'000LL},
       18'000'000'000LL, 39628LL + 5033164800LL},
  };
  return all;
}
