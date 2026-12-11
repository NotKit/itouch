// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
#include "panelitem.h"

#include <QQuickWindow>
#include <QSGSimpleTextureNode>

#include "panellink.h"

PanelLink* PanelItem::s_link = nullptr;

PanelItem::PanelItem(QQuickItem* parent) : QQuickItem(parent) {
  setFlag(ItemHasContents);
  setFlag(ItemIsFocusScope);
  setAcceptedMouseButtons(Qt::LeftButton);
  setAcceptTouchEvents(true);
  hold_.setSingleShot(true);
  hold_.setInterval(900);
  connect(&hold_, &QTimer::timeout, this, &PanelItem::menuRequested);
  connect(s_link, &PanelLink::frameReady, this, &PanelItem::update, Qt::QueuedConnection);
}

QRectF PanelItem::fitted() const {
  QSizeF f = s_link->frameSize();
  QSizeF s = f.scaled(size(), Qt::KeepAspectRatio);
  return QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height());
}

QPointF PanelItem::norm(const QPointF& p) const {
  QRectF r = fitted();
  return QPointF(qBound(0.0, (p.x() - r.x()) / r.width(), 1.0), qBound(0.0, (p.y() - r.y()) / r.height(), 1.0));
}

QSGNode* PanelItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
  auto* node = static_cast<QSGSimpleTextureNode*>(old);
  QImage img = s_link->takeFrame(nullptr);
  if (!img.isNull()) {
    QSGTexture* t = window()->createTextureFromImage(img, QQuickWindow::TextureIsOpaque);
    t->setFiltering(QSGTexture::Linear);
    if (!node) {
      node = new QSGSimpleTextureNode;
      node->setOwnsTexture(true);
    }
    node->setTexture(t);  // the old one goes with ownsTexture
    if (!hasFrame_) {
      hasFrame_ = true;
      QMetaObject::invokeMethod(this, "hasFrameChanged", Qt::QueuedConnection);
    }
  }
  if (node) node->setRect(fitted());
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
