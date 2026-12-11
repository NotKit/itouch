// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Shows the panel's frames, fitted to the item, and sends touches and the volume keys.
#pragma once
#include <QHash>
#include <QImage>
#include <QQuickItem>
#include <QTimer>

class PanelLink;

class PanelItem : public QQuickItem {
  Q_OBJECT
  Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
 public:
  explicit PanelItem(QQuickItem* parent = nullptr);
  static void setLink(PanelLink* link) { s_link = link; }
  bool hasFrame() const { return hasFrame_; }
  Q_INVOKABLE void pressSide();  // the side button: wakes a panel iOS turned off

 signals:
  void hasFrameChanged();
  void menuRequested();  // three fingers held still

 protected:
  QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override;
  void touchEvent(QTouchEvent* e) override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  void keyReleaseEvent(QKeyEvent* e) override;

 private:
  QRectF fitted() const;
  QPointF norm(const QPointF& p) const;
  void touch(int finger, int phase, const QPointF& p);
  bool key(QKeyEvent* e, bool down);

  static PanelLink* s_link;
  QImage pending_;
  bool hasFrame_ = false;
  QHash<int, int> fingers_;  // Qt touch id -> finger slot
  QTimer hold_;
};
