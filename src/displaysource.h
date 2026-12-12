// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// The zero-copy display: gpu-host's VK_LAYER_UT_ikdisplay connects here (abstract socket
// "ikpanel.display"), asks for buffers, which this allocates as gralloc buffers (libhybris'
// libui) and hands over as dma-bufs, then sends each presented image's index with a sync file.
// The render thread (PanelItem) samples the buffers as EGLImages and gives them back.
#pragma once
#include <QObject>
#include <QSize>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

struct graphic_buffer;

class DisplaySource : public QObject {
  Q_OBJECT
 public:
  struct Buffer {
    graphic_buffer* gb = nullptr;
    void* anwb = nullptr;  // its ANativeWindowBuffer, an EGL_NATIVE_BUFFER_ANDROID client buffer
  };
  struct Frame {
    int index = -1;
    uint32_t seq = 0;
    int fence = -1;  // a sync file, or -1
  };

  DisplaySource();
  ~DisplaySource() override;

  // Render thread: the buffers (when `generation` moved on, made again), the newest frame, if
  // one came since the last take, and buffers of earlier generations to free.
  int generation(std::vector<Buffer>* buffers, int* width, int* height);
  bool takeFrame(Frame* f);
  std::vector<Buffer> takeRetired();
  static void freeBuffer(const Buffer& b);
  void release(int index, uint32_t seq);  // the frame is off the screen
  bool attached() const { return attached_; }
  QSize size() {  // the buffers' size, empty before the producer asked for any
    std::lock_guard<std::mutex> l(lock_);
    return QSize(width_, height_);
  }

 signals:
  void frameReady();
  void attachedChanged(bool attached);

 private:
  void run();
  void serve(int fd);
  bool allocate(int fd, uint32_t w, uint32_t h, uint32_t format, uint32_t count);
  void setAttached(bool a);

  std::thread thread_;
  int listen_ = -1;
  std::atomic<bool> quit_{false};
  std::atomic<bool> attached_{false};
  std::mutex lock_;
  int conn_ = -1;  // the producer's connection (writes under lock_)
  int generation_ = 0;
  int width_ = 0, height_ = 0;
  std::vector<Buffer> buffers_, retired_;
  Frame pending_;
};
