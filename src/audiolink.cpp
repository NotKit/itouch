// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "audiolink.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
bool readAll(int fd, void* buf, size_t n) {
  auto* p = static_cast<char*>(buf);
  while (n) {
    ssize_t r = recv(fd, p, n, 0);
    if (r <= 0) return false;
    p += r, n -= size_t(r);
  }
  return true;
}
}  // namespace

AudioLink::AudioLink(int port) : port_(port), thread_(&AudioLink::run, this) {}

AudioLink::~AudioLink() {
  quit_ = true;
  int fd = fd_.exchange(-1);
  if (fd >= 0) shutdown(fd, SHUT_RDWR);
  thread_.join();
}

void AudioLink::run() {
  while (!quit_) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(uint16_t(port_));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    uint32_t h[4];
    if (connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || (fd_ = fd, !readAll(fd, h, sizeof h)) ||
        h[0] != 0x55414449 || h[3] != 16) {
      close(fd);
      fd_ = -1;
      for (int i = 0; i < 10 && !quit_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    pa_sample_spec ss{PA_SAMPLE_S16LE, h[1], uint8_t(h[2])};
    pa_buffer_attr attr{};
    attr.maxlength = uint32_t(-1);
    attr.tlength = uint32_t(pa_usec_to_bytes(60000, &ss));  // 60 ms
    attr.prebuf = uint32_t(-1);
    attr.minreq = uint32_t(-1);
    attr.fragsize = uint32_t(-1);
    int err = 0;
    pa_simple* pa = pa_simple_new(nullptr, "ikpanel", PA_STREAM_PLAYBACK, nullptr, "iOS", &ss, nullptr, &attr, &err);
    if (!pa) fprintf(stderr, "ikpanel: pulseaudio: %s\n", pa_strerror(err));
    char buf[8192];
    for (;;) {
      ssize_t r = recv(fd, buf, sizeof buf, 0);
      if (r <= 0) break;
      if (pa && pa_simple_write(pa, buf, size_t(r), &err) < 0) break;
    }
    if (pa) pa_simple_free(pa);
    if (fd_.exchange(-1) >= 0) close(fd);
  }
}
