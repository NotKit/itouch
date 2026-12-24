// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "panelitem.h"

#include <QDateTime>

#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTransformNode>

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

QSizeF PanelItem::frame() const {
  // Zero-copy frames never come over the panel link, so its size is only a default there.
  QSizeF f = s_link->frameSize();
  if (s_display && s_display->attached() && !s_display->size().isEmpty()) f = s_display->size();
  return f;
}

bool PanelItem::turned() const {
  const QSizeF f = frame();
  return f.width() > f.height() && width() < height();
}

// Where the panel is in the item, as the screen sees it (turned: its sides swapped).
QRectF PanelItem::fitted() const {
  QSizeF f = frame();
  if (turned()) f.transpose();
  QSizeF s = f.scaled(size(), Qt::KeepAspectRatio);
  return QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height());
}

QPointF PanelItem::norm(const QPointF& p) const {
  QRectF r = fitted();
  QPointF n((p.x() - r.x()) / r.width(), (p.y() - r.y()) / r.height());
  if (turned()) n = QPointF(n.y(), 1.0 - n.x());  // the panel's top is the screen's right side
  return QPointF(qBound(0.0, n.x(), 1.0), qBound(0.0, n.y(), 1.0));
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
  auto* root = static_cast<QSGTransformNode*>(old);
  auto* node = root ? static_cast<QSGSimpleTextureNode*>(root->firstChild()) : nullptr;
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
    delete root;  // and its child
    return nullptr;
  }
  if (!root) {
    root = new QSGTransformNode;
    node = new QSGSimpleTextureNode;
    node->setOwnsTexture(false);
    node->setFiltering(QSGTexture::Linear);
    root->appendChildNode(node);
  }
  node->setTexture(show);
  const QRectF r = fitted();
  QMatrix4x4 m;
  if (turned()) {
    // Drawn landscape at the origin, then turned so that its top runs down the right side.
    m.translate(float(r.right()), float(r.top()));
    m.rotate(90, 0, 0, 1);
    node->setRect(0, 0, r.height(), r.width());
  } else {
    node->setRect(r);
  }
  root->setMatrix(m);
  if (!hasFrame_) {
    hasFrame_ = true;
    QMetaObject::invokeMethod(this, "hasFrameChanged", Qt::QueuedConnection);
  }
  return root;
}

void PanelItem::touch(int finger, int phase, const QPointF& p) {
  QPointF n = norm(p);
  QMetaObject::invokeMethod(s_link, "sendTouch", Qt::QueuedConnection, Q_ARG(int, finger), Q_ARG(int, phase),
                            Q_ARG(float, float(n.x())), Q_ARG(float, float(n.y())));
}

void PanelItem::press(int page, int usage) {
  for (bool down : {true, false})
    QMetaObject::invokeMethod(s_link, "sendHidKey", Qt::QueuedConnection, Q_ARG(int, page), Q_ARG(int, usage),
                              Q_ARG(bool, down));
}
void PanelItem::pressBack() { press(0x07, 0x29); }
void PanelItem::pressHome() { press(0x0C, 0x60); }

// iDroid's TvRemote: a swipe moves the focus one step, a tap selects, a hold is the TV button.
// Directions are the picture's, which may be shown turned.
void PanelItem::remoteStroke(const QPointF& d, qint64 ms) {
  const QPointF p = turned() ? QPointF(d.y(), -d.x()) : d;
  if (qMax(qAbs(p.x()), qAbs(p.y())) <= 24) return ms >= 500 ? pressHome() : press(0x07, 0x28);
  if (qAbs(p.x()) > qAbs(p.y())) press(0x07, p.x() > 0 ? 0x4F : 0x50);
  else press(0x07, p.y() > 0 ? 0x51 : 0x52);
}

// Two fingers tapped are Back (Ubuntu Touch has no back button), three held the menu.
void PanelItem::remoteTouch(QTouchEvent* e) {
  e->accept();
  if (e->type() == QEvent::TouchCancel) {
    remoteFingers_ = 0;
    hold_.stop();
    return;
  }
  const auto& points = e->touchPoints();
  if (e->type() == QEvent::TouchBegin) {
    remoteFingers_ = 0;
    remoteMoved_ = false;
    remoteFrom_ = points.first().pos();
    remoteAt_ = QDateTime::currentMSecsSinceEpoch();
  }
  int down = 0;
  for (const QTouchEvent::TouchPoint& tp : points) {
    if (tp.state() != Qt::TouchPointReleased) down++;
    if ((tp.pos() - tp.startPos()).manhattanLength() > 40) remoteMoved_ = true;
  }
  remoteFingers_ = qMax(remoteFingers_, points.size());
  if (down >= 3 && !remoteMoved_) {
    if (!hold_.isActive()) hold_.start();
  } else {
    hold_.stop();
  }
  if (e->type() != QEvent::TouchEnd) return;
  const qint64 ms = QDateTime::currentMSecsSinceEpoch() - remoteAt_;
  if (remoteFingers_ == 1) remoteStroke(points.first().pos() - remoteFrom_, ms);
  else if (remoteFingers_ == 2 && !remoteMoved_ && ms < 500) pressBack();
  remoteFingers_ = 0;
}

void PanelItem::touchEvent(QTouchEvent* e) {
  if (remote_) return remoteTouch(e);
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
  if (remote_) remoteFrom_ = e->localPos(), remoteAt_ = QDateTime::currentMSecsSinceEpoch();
  else touch(0, 0, e->localPos());
  e->accept();
}
void PanelItem::mouseMoveEvent(QMouseEvent* e) {
  if (!remote_) touch(0, 1, e->localPos());
}
void PanelItem::mouseReleaseEvent(QMouseEvent* e) {
  if (remote_) remoteStroke(e->localPos() - remoteFrom_, QDateTime::currentMSecsSinceEpoch() - remoteAt_);
  else touch(0, 2, e->localPos());
}

// A keyboard's key, evdev's code to the HID keyboard page's usage (0: none).
static int hidUsage(quint32 evdev) {
  static const unsigned char kUsage[128] = {
      0,    0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A, 0x2B,  // 0-15
      0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0, 0x04, 0x16,  // 16-31
      0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34, 0x35, 0xE1, 0x31, 0x1D, 0x1B, 0x06, 0x19,  // 32-47
      0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, 0xE2, 0x2C, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E,  // 48-63
      0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, 0x60, 0x61, 0x56, 0x5C, 0x5D, 0x5E, 0x57, 0x59,  // 64-79
      0x5A, 0x5B, 0x62, 0x63, 0,    0,    0x64, 0x44, 0x45, 0,    0,    0,    0,    0,    0,    0,     // 80-95
      0x58, 0xE4, 0x54, 0x46, 0xE6, 0,    0x4A, 0x52, 0x4B, 0x50, 0x4F, 0x4D, 0x51, 0x4E, 0x49, 0x4C,  // 96-111
      0,    0,    0,    0,    0,    0,    0x67, 0,    0x48, 0,    0,    0,    0,    0xE3, 0xE7, 0x65,  // 112-127
  };
  return evdev < 128 ? kUsage[evdev] : 0;
}

bool PanelItem::key(QKeyEvent* e, bool down) {
  int page = 0x0C, usage = 0;
  switch (e->key()) {
    case Qt::Key_VolumeUp: usage = 0xE9; break;
    case Qt::Key_VolumeDown: usage = 0xEA; break;
    case Qt::Key_PowerOff:
    case Qt::Key_PowerDown: usage = 0x30; break;
    default:
      // Wayland's key codes are evdev's plus 8.
      page = 0x07;
      usage = e->nativeScanCode() > 8 ? hidUsage(e->nativeScanCode() - 8) : 0;
      if (!usage) return false;
      if (remote_ && usage == 0x4A) page = 0x0C, usage = 0x60;       // Home: the TV button
      else if (remote_ && usage == 0x2C) page = 0x0C, usage = 0xCD;  // Space: Play/Pause
  }
  if (e->isAutoRepeat()) return true;  // the system repeats a held key itself
  QMetaObject::invokeMethod(s_link, "sendHidKey", Qt::QueuedConnection, Q_ARG(int, page), Q_ARG(int, usage),
                            Q_ARG(bool, down));
  return true;
}
void PanelItem::keyPressEvent(QKeyEvent* e) { e->setAccepted(key(e, true)); }
void PanelItem::keyReleaseEvent(QKeyEvent* e) { e->setAccepted(key(e, false)); }

// A notch (120) is 3 of the link's units, as iDroid scales Android's scroll axes; up is positive.
void PanelItem::wheelEvent(QWheelEvent* e) {
  QPoint a = e->angleDelta();
  if (turned()) a = QPoint(a.y(), -a.x());
  const float dy = a.y() / 40.0f, dx = -a.x() / 40.0f;
  if (dy != 0 || dx != 0)
    QMetaObject::invokeMethod(s_link, "sendWheel", Qt::QueuedConnection, Q_ARG(float, dy), Q_ARG(float, dx));
  e->accept();
}

void PanelItem::pressSide() {
  for (bool down : {true, false})
    QMetaObject::invokeMethod(s_link, "sendKey", Qt::QueuedConnection, Q_ARG(int, 0x30), Q_ARG(bool, down));
}
