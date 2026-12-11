// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The speaker: ikernel's audio link (16-byte 'IDAU' header, then PCM) played through PulseAudio.
#pragma once
#include <atomic>
#include <thread>

class AudioLink {
 public:
  explicit AudioLink(int port = 27043);
  ~AudioLink();

 private:
  void run();
  int port_;
  std::atomic<bool> quit_{false};
  std::atomic<int> fd_{-1};
  std::thread thread_;
};
