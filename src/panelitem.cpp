// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "panelitem.h"

#include <QDateTime>

#include <QQuickWindow>
#include <QSGSimpleTextureNode>

#include "displaysource.h"
#include "panellink.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <unistd.h>

PanelLink* PanelItem::s_link = nullptr;
DisplaySource* PanelItem::s_display = nullptr;

namespace {
#ifndef EGL_NATIVE_BUFFER_ANDROID
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#endif
#ifndef EGL_SYNC_NATIVE_FENCE_ANDROID
#define EGL_SYNC_NATIVE_FENCE_ANDROID 0x3144
#define EGL_SYNC_NATIVE_FENCE_FD_ANDROID 0x3145
#endif
struct Egl {
  PFNEGLCREATEIMAGEKHRPROC createImage;
  PFNEGLDESTROYIMAGEKHRPROC destroyImage;
  PFNGLEGLIMAGETARGETTEXTURE2DOESPROC targetTexture;
  PFNEGLCREATESYNCKHRPROC createSync;
  PFNEGLDESTROYSYNCKHRPROC destroySync;
  PFNEGLWAITSYNCKHRPROC waitSync;
  PFNEGLCLIENTWAITSYNCKHRPROC clientWait;
};
const Egl& egl() {
  static Egl e = {
      reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR")),
      reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR")),
      reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES")),
      reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR")),
      reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR")),
      reinterpret_cast<PFNEGLWAITSYNCKHRPROC>(eglGetProcAddress("eglWaitSyncKHR")),
      reinterpret_cast<PFNEGLCLIENTWAITSYNCKHRPROC>(eglGetProcAddress("eglClientWaitSyncKHR")),
  };
  return e;
}
}  // namespace

PanelItem::PanelItem(QQuickItem* parent) : QQuickItem(parent) {
  setFlag(ItemHasContents);
  setFlag(ItemIsFocusScope);
  setAcceptedMouseButtons(Qt::LeftButton);
  setAcceptTouchEvents(true);
  hold_.setSingleShot(true);
  hold_.setInterval(900);
  connect(&hold_, &QTimer::timeout, this, &PanelItem::menuRequested);
  connect(s_link, &PanelLink::frameReady, this, &PanelItem::update, Qt::QueuedConnection);
  if (s_display) connect(s_display, &DisplaySource::frameReady, this, &PanelItem::update, Qt::QueuedConnection);
  connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow* w) {
    if (w) connect(w, &QQuickWindow::frameSwapped, this, [this] { swaps_++; }, Qt::DirectConnection);
  });
}

QRectF PanelItem::fitted() const {
  // Zero-copy frames never come over the panel link, so its size is only a default there.
  QSizeF f = s_link->frameSize();
  if (s_display && s_display->attached() && !s_display->size().isEmpty()) f = s_display->size();
  QSizeF s = f.scaled(size(), Qt::KeepAspectRatio);
  return QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height());
}

QPointF PanelItem::norm(const QPointF& p) const {
  QRectF r = fitted();
  return QPointF(qBound(0.0, (p.x() - r.x()) / r.width(), 1.0), qBound(0.0, (p.y() - r.y()) / r.height(), 1.0));
}

void PanelItem::pollReleases(bool all) {
  EGLDisplay dpy = eglGetCurrentDisplay();
  for (size_t i = 0; i < releases_.size();) {
    Release& r = releases_[i];
    EGLint st = egl().clientWait(dpy, r.sync, 0, all ? EGL_FOREVER_KHR : 0);
    if (st == EGL_CONDITION_SATISFIED_KHR || st == EGL_FALSE) {
      egl().destroySync(dpy, r.sync);
      if (s_display) s_display->release(r.index, r.seq);
      releases_.erase(releases_.begin() + long(i));
    } else {
      i++;
    }
  }
}

void PanelItem::dropDisplay() {
  pollReleases(true);
  EGLDisplay dpy = eglGetCurrentDisplay();
  for (Shown& s : shown_) {
    delete s.texture;
    glDeleteTextures(1, &s.tex);
    if (s.image) egl().destroyImage(dpy, s.image);
  }
  shown_.clear();
  shownIndex_ = -1;
}

bool PanelItem::updateDisplay(QSGTexture** show) {
  std::vector<DisplaySource::Buffer> buffers;
  int w = 0, h = 0;
  const int gen = s_display->generation(&buffers, &w, &h);
  if (gen != displayGen_) {
    dropDisplay();
    for (const auto& b : s_display->takeRetired()) DisplaySource::freeBuffer(b);
    EGLDisplay dpy = eglGetCurrentDisplay();
    const EGLint attrs[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    for (const auto& b : buffers) {
      Shown s;
      s.image = egl().createImage(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, b.anwb, attrs);
      glGenTextures(1, &s.tex);
      glBindTexture(GL_TEXTURE_2D, s.tex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      if (s.image) egl().targetTexture(GL_TEXTURE_2D, s.image);
      else qWarning("ikpanel: display: no EGLImage of a buffer (%#x)", eglGetError());
      s.texture = window()->createTextureFromId(s.tex, QSize(w, h), QQuickWindow::TextureIsOpaque);
      s.texture->setFiltering(QSGTexture::Linear);
      shown_.push_back(s);
    }
    displayGen_ = gen;
  }
  pollReleases(false);
  DisplaySource::Frame f;
  if (s_display->takeFrame(&f)) {
    EGLDisplay dpy = eglGetCurrentDisplay();
    if (f.fence >= 0) {
      // The GPU waits for the producer's drawing; the fence's descriptor is the sync's now.
      const EGLint attrs[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, f.fence, EGL_NONE};
      EGLSyncKHR sync = egl().createSync(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, attrs);
      if (sync != EGL_NO_SYNC_KHR) {
        const qint64 w0 = QDateTime::currentMSecsSinceEpoch();
        egl().waitSync(dpy, sync, 0);
        waitMs_ += QDateTime::currentMSecsSinceEpoch() - w0;
        egl().destroySync(dpy, sync);
      } else {
        close(f.fence);
      }
    }
    // The one shown so far goes back once what the GPU drew with it is done.
    if (shownIndex_ >= 0) {
      EGLSyncKHR done = egl().createSync(dpy, EGL_SYNC_FENCE_KHR, nullptr);
      if (done != EGL_NO_SYNC_KHR) releases_.push_back(Release{shownIndex_, shownSeq_, done});
      else s_display->release(shownIndex_, shownSeq_);
    }
    shownIndex_ = f.index;
    shownSeq_ = f.seq;
    // IKPANEL_STATS: frames shown and how many arrived between two renders (dropped)
    static const bool stats = qEnvironmentVariableIsSet("IKPANEL_STATS");
    if (stats) {
      static qint64 at = 0;
      static int shown = 0, skipped = 0;
      static uint32_t lastSeq = 0;
      const qint64 t = QDateTime::currentMSecsSinceEpoch();
      if (lastSeq && f.seq > lastSeq + 1) skipped += f.seq - lastSeq - 1;
      lastSeq = f.seq;
      shown++;
      if (!at) at = t;
      if (t - at >= 5000) {
        qInfo("ikpanel: stats: %.1f fps shown, %d dropped, %zu releases pending, %d swaps, wait %lld ms, render gap max %lld ms",
              shown * 1000.0 / (t - at), skipped, releases_.size(), swaps_.exchange(0), (long long)waitMs_,
              (long long)gapMax_);
        waitMs_ = gapMax_ = 0;
        at = t, shown = skipped = 0;
      }
    }
  }
  if (shownIndex_ < 0 || shownIndex_ >= int(shown_.size())) return false;
  *show = shown_[size_t(shownIndex_)].texture;
  return true;
}

QSGNode* PanelItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
  {
    const qint64 t = QDateTime::currentMSecsSinceEpoch();
    if (lastRender_ && t - lastRender_ > gapMax_) gapMax_ = t - lastRender_;
    lastRender_ = t;
  }
  auto* node = static_cast<QSGSimpleTextureNode*>(old);
  QSGTexture* show = nullptr;
  QImage img = s_link->takeFrame(nullptr);
  const bool display = s_display && updateDisplay(&show);
  if (!display) {
    if (!img.isNull()) {
      delete panelTexture_;
      panelTexture_ = window()->createTextureFromImage(img, QQuickWindow::TextureIsOpaque);
      panelTexture_->setFiltering(QSGTexture::Linear);
    }
    show = panelTexture_;
  }
  if (!show) {
    delete node;
    return nullptr;
  }
  if (!node) {
    node = new QSGSimpleTextureNode;
    node->setOwnsTexture(false);
    node->setFiltering(QSGTexture::Linear);
  }
  node->setTexture(show);
  node->setRect(fitted());
  if (!hasFrame_) {
    hasFrame_ = true;
    QMetaObject::invokeMethod(this, "hasFrameChanged", Qt::QueuedConnection);
  }
  return node;
}

void PanelItem::touch(int finger, int phase, const QPointF& p) {
  QPointF n = norm(p);
  QMetaObject::invokeMethod(s_link, "sendTouch", Qt::QueuedConnection, Q_ARG(int, finger), Q_ARG(int, phase),
                            Q_ARG(float, float(n.x())), Q_ARG(float, float(n.y())));
}

void PanelItem::touchEvent(QTouchEvent* e) {
  if (e->type() == QEvent::TouchCancel) {
    for (int f : fingers_) touch(f, 3, QPointF());
    fingers_.clear();
    hold_.stop();
    e->accept();
    return;
  }
  for (const QTouchEvent::TouchPoint& tp : e->touchPoints()) {
    int id = tp.id();
    switch (tp.state()) {
      case Qt::TouchPointPressed: {
        int slot = 0;
        while (std::find(fingers_.cbegin(), fingers_.cend(), slot) != fingers_.cend()) ++slot;
        fingers_.insert(id, slot);
        touch(slot, 0, tp.pos());
        break;
      }
      case Qt::TouchPointMoved:
        if (fingers_.contains(id)) touch(fingers_.value(id), 1, tp.pos());
        if ((tp.pos() - tp.startPos()).manhattanLength() > 40) hold_.stop();
        break;
      case Qt::TouchPointReleased:
        if (fingers_.contains(id)) touch(fingers_.take(id), 2, tp.pos());
        break;
      default:
        break;
    }
  }
  if (fingers_.size() >= 3) {
    if (!hold_.isActive()) hold_.start();
  } else {
    hold_.stop();
  }
  e->accept();
}

// A mouse (a desktop test, or a pointer on a dock) is finger 0.
void PanelItem::mousePressEvent(QMouseEvent* e) {
  forceActiveFocus();
  touch(0, 0, e->localPos());
  e->accept();
}
void PanelItem::mouseMoveEvent(QMouseEvent* e) { touch(0, 1, e->localPos()); }
void PanelItem::mouseReleaseEvent(QMouseEvent* e) { touch(0, 2, e->localPos()); }

bool PanelItem::key(QKeyEvent* e, bool down) {
  int usage = 0;
  switch (e->key()) {
    case Qt::Key_VolumeUp: usage = 0xE9; break;
    case Qt::Key_VolumeDown: usage = 0xEA; break;
    case Qt::Key_PowerOff:
    case Qt::Key_PowerDown: usage = 0x30; break;
    default: return false;
  }
  if (e->isAutoRepeat()) return true;
  QMetaObject::invokeMethod(s_link, "sendKey", Qt::QueuedConnection, Q_ARG(int, usage), Q_ARG(bool, down));
  return true;
}
void PanelItem::keyPressEvent(QKeyEvent* e) { e->setAccepted(key(e, true)); }
void PanelItem::keyReleaseEvent(QKeyEvent* e) { e->setAccepted(key(e, false)); }

void PanelItem::pressSide() {
  for (bool down : {true, false})
    QMetaObject::invokeMethod(s_link, "sendKey", Qt::QueuedConnection, Q_ARG(int, 0x30), Q_ARG(bool, down));
}
