// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The devices the system can be, in the order iDroid's Device.listed gives them: one firmware build each, of which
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
  // Its home in the data dir: the model, as a name (iPhone14,7: iphone14-7). Each model has its
  // own, so another iPhone can join without moving anything.
  QString dir() const { return model.toLower().replace(QLatin1Char(','), QLatin1Char('-')); }
  bool mac() const { return model.startsWith(QLatin1String("MacBook")); }
  // iOS proper, with SpringBoard and iDroid's daemons: where apps (IPAs) install.
  bool ios() const { return model.startsWith(QLatin1String("iPhone")) || model.startsWith(QLatin1String("iPad")); }
};

inline const QVector<Device>& devices() {
  static const QVector<Device> all = {
      {"iPhone14,7", "iPhone 14", "iOS", "27.2.1", "24B156",
       "https://updates.cdn-apple.com/2026FallFCS/c88fcdd7-5c0b-4f57-81f3-42fc081327fc/"
       "iPhone14,7_27.2.1_24B156_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.d27ap.im4p", "141-08824-252.dmg", "141-09773-235.dmg.aea",
        "141-10327-223.dmg.aea"},
       {14'487'942'246LL, 6'388'701'698LL, 10'000'000LL, 10'000'000LL, 300'000'000LL},
       34'000'000'000LL, 51588LL + 8965061LL + 2415919104LL + 8388608000LL},
      // The phone's chip and build, as iPadOS; laid out as the phone's firmware, App (Safari)
      // cryptex and all.
      {"iPad14,1", "iPad mini (6th generation)", "iPadOS", "27.2.1", "24B156",
       "https://updates.cdn-apple.com/2026FallFCS/3817acb0-03ca-45b0-9e74-e37622c5d7a6/"
       "iPad_Fall_2021_27.2.1_24B156_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.j310ap.im4p", "141-08824-252.dmg", "141-09336-234.dmg.aea",
        "141-10472-224.dmg.aea"},
       {14'487'942'246LL, 6'388'701'698LL, 10'000'000LL, 10'000'000LL, 300'000'000LL},
       34'000'000'000LL, 40094LL + 8965061LL + 2415919104LL + 8053063680LL},
      // MacBook Air (M1): OS and App (Safari) cryptexes. The landscape panel follows the screen.
      {"MacBookAir10,1", "MacBook Air", "macOS", "27.2.1", "26B131",
       "https://updates.cdn-apple.com/2026FallFCS/c202a724-db7e-4d56-917b-110aa0226507/"
       "UniversalMac_27.2.1_26B131_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.j313ap.im4p", "141-12233-179.dmg", "141-12293-176.dmg.aea",
        "141-12228-174.dmg.aea"},
       {18'000'000'000LL, 6'440'000'000LL, 10'000'000LL, 10'000'000LL, 300'000'000LL},
       42'000'000'000LL, 43125LL + 32865328LL + 2415919104LL + 11274289152LL},
      {"Watch7,1", "Apple Watch Series 9", "watchOS", "27.2", "24S118",
       "https://updates.cdn-apple.com/2026FallFCS/fullrestores/142-48899/8300757E-0764-4393-ACB8-F3B486BF7D19/"
       "Watch7,1_27.2_24S118_Restore.ipsw",
       {"Firmware/all_flash/DeviceTree.n207sap.im4p", "141-08453-168.dmg.aea"},
       {11'201'016'522LL, 0, 10'000'000LL, 10'000'000LL, 300'000'000LL},
       18'000'000'000LL, 39628LL + 5033164800LL},
  };
  return all;
}
