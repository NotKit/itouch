// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// Shows the panel's frames, fitted to the item (a landscape panel on a portrait screen turned a
// quarter clockwise, the Mac's), and sends touches, keys and the scroll wheel.
#pragma once

#include <atomic>
#include <QHash>
#include <vector>
#include <QImage>
#include <QQuickItem>
#include <QTimer>

class PanelLink;
class DisplaySource;
class QSGTexture;

class PanelItem : public QQuickItem {
  Q_OBJECT
  Q_PROPERTY(bool remote MEMBER remote_)  // an Apple TV: touches are its remote's keys
  Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
 public:
  explicit PanelItem(QQuickItem* parent = nullptr);
  static void setLink(PanelLink* link) { s_link = link; }
  static void setDisplay(DisplaySource* d) { s_display = d; }
  bool hasFrame() const { return hasFrame_; }
  Q_INVOKABLE void pressBack();
  Q_INVOKABLE void pressHome();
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
  void wheelEvent(QWheelEvent* e) override;

 private:
  QSizeF frame() const;
  bool turned() const;  // the panel is shown a quarter turn clockwise
  QRectF fitted() const;
  QPointF norm(const QPointF& p) const;
  void touch(int finger, int phase, const QPointF& p);
  bool key(QKeyEvent* e, bool down);
  void press(int page, int usage);
  void remoteTouch(QTouchEvent* e);
  void remoteStroke(const QPointF& d, qint64 ms);

  // The zero-copy display (render thread): the buffers as textures, the one shown, and the
  // ones shown before, given back once the GPU is past them.
  bool updateDisplay(QSGTexture** show);
  void dropDisplay();
  struct Shown {
    void* image = nullptr;  // EGLImageKHR
    unsigned tex = 0;
    QSGTexture* texture = nullptr;
  };
  struct Release {
    int index;
    uint32_t seq;
    void* sync;  // EGLSyncKHR
  };
  void pollReleases(bool all);
  std::vector<Shown> shown_;
  std::vector<Release> releases_;
  int displayGen_ = -1, shownIndex_ = -1;
  uint32_t shownSeq_ = 0;
  QSGTexture* panelTexture_ = nullptr;

  static PanelLink* s_link;
  static DisplaySource* s_display;
  QImage pending_;
  bool hasFrame_ = false;
  bool remote_ = false;
  int remoteFingers_ = 0;  // the most down at once in this gesture
  bool remoteMoved_ = false;
  QPointF remoteFrom_;
  qint64 remoteAt_ = 0;
  QHash<int, int> fingers_;  // Qt touch id -> finger slot
  QTimer hold_;
  // IKPANEL_STATS
  qint64 waitMs_ = 0, gapMax_ = 0, lastRender_ = 0;
  std::atomic<int> swaps_{0};
};
