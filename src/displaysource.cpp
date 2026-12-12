// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "displaysource.h"

#include <dlfcn.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace {
constexpr uint32_t kSwapchain = 0x57534b49, kBuffer = 0x46424b49, kFrame = 0x52464b49, kRelease = 0x4c524b49;
constexpr uint32_t kUsageHwTexture = 0x100;  // GRALLOC_USAGE_HW_TEXTURE: linear RGBA here

// libhybris' libui (Android's GraphicBuffer through the system's allocator).
struct Ui {
  graphic_buffer* (*create)(uint32_t, uint32_t, int32_t, uint32_t) = nullptr;
  void* (*native)(graphic_buffer*) = nullptr;
  uint32_t (*stride)(graphic_buffer*) = nullptr;
  void (*free)(graphic_buffer*) = nullptr;
  bool ok = false;
};
Ui& ui() {
  static Ui u = [] {
    Ui v;
    void* h = dlopen("libui.so.1", RTLD_NOW);
    if (!h) {
      fprintf(stderr, "ikpanel: display: %s\n", dlerror());
      return v;
    }
    *reinterpret_cast<void**>(&v.create) = dlsym(h, "graphic_buffer_new_sized");
    *reinterpret_cast<void**>(&v.native) = dlsym(h, "graphic_buffer_get_native_buffer");
    *reinterpret_cast<void**>(&v.stride) = dlsym(h, "graphic_buffer_get_stride");
    *reinterpret_cast<void**>(&v.free) = dlsym(h, "graphic_buffer_free");
    v.ok = v.create && v.native && v.stride && v.free;
    return v;
  }();
  return u;
}

// ANativeWindowBuffer's native_handle_t, on 64-bit Android 10 and later.
struct NativeHandle {
  int version, numFds, numInts, data[];
};
constexpr size_t kAnwbHandle = 96;

bool sendWords(int fd, const uint32_t* w, size_t n, int pass) {
  iovec iov = {const_cast<uint32_t*>(w), n * 4};
  char control[CMSG_SPACE(sizeof(int))] = {};
  msghdr m = {};
  m.msg_iov = &iov;
  m.msg_iovlen = 1;
  if (pass >= 0) {
    m.msg_control = control;
    m.msg_controllen = sizeof control;
    cmsghdr* c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &pass, sizeof(int));
  }
  return sendmsg(fd, &m, MSG_NOSIGNAL) == ssize_t(n * 4);
}
}  // namespace

DisplaySource::DisplaySource() {
  listen_ = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  sockaddr_un a = {};
  a.sun_family = AF_UNIX;
  const char name[] = "ikpanel.display";
  memcpy(a.sun_path + 1, name, sizeof name - 1);
  if (listen_ < 0 ||
      bind(listen_, reinterpret_cast<sockaddr*>(&a), socklen_t(offsetof(sockaddr_un, sun_path) + sizeof name)) != 0 ||
      listen(listen_, 2) != 0) {
    perror("ikpanel: display socket");
    if (listen_ >= 0) close(listen_);
    listen_ = -1;
    return;
  }
  thread_ = std::thread(&DisplaySource::run, this);
}

DisplaySource::~DisplaySource() {
  quit_ = true;
  if (listen_ >= 0) shutdown(listen_, SHUT_RDWR);
  {
    std::lock_guard<std::mutex> l(lock_);
    if (conn_ >= 0) shutdown(conn_, SHUT_RDWR);
  }
  if (thread_.joinable()) thread_.join();
  if (listen_ >= 0) close(listen_);
}

void DisplaySource::setAttached(bool a) {
  if (attached_.exchange(a) != a) emit attachedChanged(a);
}

void DisplaySource::run() {
  if (!ui().ok) fprintf(stderr, "ikpanel: display: no libui, zero-copy display off\n");
  while (!quit_) {
    int fd = accept4(listen_, nullptr, nullptr, SOCK_CLOEXEC);
    if (fd < 0) {
      if (quit_) break;
      usleep(100000);
      continue;
    }
    serve(fd);
  }
}

// The handle's first dma-buf: Qualcomm's gralloc puts it first, MediaTek's after a
// gralloc_extra fd that nothing else can import.
static int dmabufOf(const NativeHandle* nh) {
  for (int i = 0; i < nh->numFds; i++) {
    char path[64], link[64] = {};
    snprintf(path, sizeof path, "/proc/self/fd/%d", nh->data[i]);
    if (readlink(path, link, sizeof link - 1) > 0 &&
        (!strncmp(link, "/dmabuf:", 8) || !strncmp(link, "anon_inode:dmabuf", 17)))
      return nh->data[i];
  }
  return nh->numFds > 0 ? nh->data[0] : -1;
}

bool DisplaySource::allocate(int fd, uint32_t w, uint32_t h, uint32_t format, uint32_t count) {
  if (!ui().ok || count == 0 || count > 8 || w == 0 || h == 0 || w > 8192 || h > 8192) return false;
  std::vector<Buffer> fresh;
  for (uint32_t i = 0; i < count; i++) {
    Buffer b;
    b.gb = ui().create(w, h, int32_t(format), kUsageHwTexture);
    if (!b.gb) break;
    b.anwb = ui().native(b.gb);
    fresh.push_back(b);
  }
  bool ok = fresh.size() == count;
  for (uint32_t i = 0; ok && i < count; i++) {
    auto* nh = *reinterpret_cast<NativeHandle* const*>(static_cast<char*>(fresh[i].anwb) + kAnwbHandle);
    int dmabuf = nh ? dmabufOf(nh) : -1;
    off_t size = dmabuf >= 0 ? lseek(dmabuf, 0, SEEK_END) : 0;
    uint32_t msg[4] = {kBuffer, i, ui().stride(fresh[i].gb) * 4, uint32_t(size)};
    ok = dmabuf >= 0 && sendWords(fd, msg, 4, dmabuf);
  }
  if (!ok) {
    fprintf(stderr, "ikpanel: display: cannot hand over %u buffers of %ux%u\n", count, w, h);
    for (const Buffer& b : fresh) freeBuffer(b);
    return false;
  }
  std::lock_guard<std::mutex> l(lock_);
  retired_.insert(retired_.end(), buffers_.begin(), buffers_.end());
  buffers_ = std::move(fresh);
  width_ = int(w), height_ = int(h);
  generation_++;
  if (pending_.fence >= 0) close(pending_.fence);
  pending_ = Frame();
  fprintf(stderr, "ikpanel: display: %u buffers of %ux%u, zero-copy\n", count, w, h);
  return true;
}

void DisplaySource::serve(int fd) {
  {
    std::lock_guard<std::mutex> l(lock_);
    conn_ = fd;
  }
  while (!quit_) {
    uint32_t w[8];
    char control[CMSG_SPACE(sizeof(int) * 4)];
    iovec iov = {w, sizeof w};
    msghdr m = {};
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = sizeof control;
    ssize_t n = recvmsg(fd, &m, MSG_CMSG_CLOEXEC);
    if (n <= 0) break;
    int got = -1;
    for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c))
      if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
        size_t k = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        int fds[4];
        memcpy(fds, CMSG_DATA(c), k * sizeof(int));
        for (size_t i = 0; i < k; i++)
          if (got < 0) got = fds[i];
          else close(fds[i]);
      }
    if (n >= 20 && w[0] == kSwapchain) {
      if (got >= 0) close(got);
      if (!allocate(fd, w[1], w[2], w[3], w[4])) break;
      setAttached(true);
    } else if (n >= 16 && w[0] == kFrame) {
      Frame dropped;
      {
        std::lock_guard<std::mutex> l(lock_);
        if (int(w[1]) >= int(buffers_.size())) {
          if (got >= 0) close(got);
          continue;
        }
        dropped = pending_;  // one the screen never took: back at once
        pending_ = Frame{int(w[1]), w[2], w[3] ? got : -1};
        if (!w[3] && got >= 0) close(got);
      }
      if (dropped.index >= 0) {
        if (dropped.fence >= 0) close(dropped.fence);
        release(dropped.index, dropped.seq);
      }
      emit frameReady();
    } else if (got >= 0) {
      close(got);
    }
  }
  setAttached(false);
  std::lock_guard<std::mutex> l(lock_);
  conn_ = -1;
  close(fd);
  if (pending_.fence >= 0) close(pending_.fence);
  pending_ = Frame();
  // The buffers stay until the render thread has let them go.
  retired_.insert(retired_.end(), buffers_.begin(), buffers_.end());
  buffers_.clear();
  generation_++;
}

int DisplaySource::generation(std::vector<Buffer>* buffers, int* width, int* height) {
  std::lock_guard<std::mutex> l(lock_);
  if (buffers) *buffers = buffers_;
  if (width) *width = width_;
  if (height) *height = height_;
  return generation_;
}

bool DisplaySource::takeFrame(Frame* f) {
  std::lock_guard<std::mutex> l(lock_);
  if (pending_.index < 0) return false;
  *f = pending_;
  pending_ = Frame();
  return true;
}

std::vector<DisplaySource::Buffer> DisplaySource::takeRetired() {
  std::lock_guard<std::mutex> l(lock_);
  std::vector<Buffer> r;
  r.swap(retired_);
  return r;
}

void DisplaySource::freeBuffer(const Buffer& b) {
  if (b.gb && ui().free) ui().free(b.gb);
}

void DisplaySource::release(int index, uint32_t seq) {
  std::lock_guard<std::mutex> l(lock_);
  if (conn_ < 0) return;
  uint32_t msg[3] = {kRelease, uint32_t(index), seq};
  sendWords(conn_, msg, 3, -1);
}
