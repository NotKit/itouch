// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// iTouch (ikpanel): a Lomiri window onto iOS running under ikernel (iDroid) on the same phone,
// with iDroid's setup: the firmware from Apple, fwprep, and the settings boot.sh reads.
#include <QGuiApplication>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickView>
#include <QThread>
#include <QTimer>

#include "audiolink.h"
#include "displaysource.h"
#include "firmwaredownload.h"
#include "firmwareinstall.h"
#include "ios.h"
#include "ipainstaller.h"
#include "panelitem.h"
#include "panellink.h"
#include "setup.h"

int main(int argc, char** argv) {
  qputenv("PULSE_PROP", "media.role=multimedia");
  QGuiApplication app(argc, argv);
  // Lomiri matches the surface to the app it launched by this id: a click's APP_ID, or the
  // .desktop's name for an app launched as a legacy one.
  QString appId = qEnvironmentVariable("APP_ID");
  if (appId.isEmpty()) appId = qEnvironmentVariable("IKPANEL_APP_ID", QStringLiteral("ikpanel"));
  QGuiApplication::setDesktopFileName(appId);
  app.setApplicationName(QStringLiteral("itouch.thekit"));
  app.setApplicationVersion(QStringLiteral(ITOUCH_VERSION));

  QThread linkThread;
  auto* link = new PanelLink;
  link->moveToThread(&linkThread);
  QObject::connect(&linkThread, &QThread::started, link, &PanelLink::start);
  QObject::connect(&linkThread, &QThread::finished, link, &QObject::deleteLater);
  PanelItem::setLink(link);
  DisplaySource display;  // gpu-host's zero-copy pictures, where its ikdisplay layer connects
  PanelItem::setDisplay(&display);
  QObject::connect(&display, &DisplaySource::attachedChanged, link,
                   [link](bool attached) { link->setHostPictures(!attached); }, Qt::QueuedConnection);

  Ios ios;
  QObject::connect(link, &PanelLink::connectedChanged, &ios, &Ios::setConnected);
  QObject::connect(link, &PanelLink::powerChanged, &ios, &Ios::setPanelOn);
  linkThread.start();
  AudioLink audio;

  Setup setup;
  FirmwareDownload download;
  FirmwareInstall install;
  IpaInstaller ipa;

  qmlRegisterType<PanelItem>("Ikpanel", 1, 0, "Panel");
  QQuickView view;
  view.setColor(Qt::black);
  view.rootContext()->setContextProperty(QStringLiteral("ios"), &ios);
  view.rootContext()->setContextProperty(QStringLiteral("setup"), &setup);
  view.rootContext()->setContextProperty(QStringLiteral("download"), &download);
  view.rootContext()->setContextProperty(QStringLiteral("install"), &install);
  view.rootContext()->setContextProperty(QStringLiteral("ipa"), &ipa);
  view.setResizeMode(QQuickView::SizeRootObjectToView);
  view.setSource(QUrl(QStringLiteral("qrc:/Main.qml")));
  if (qEnvironmentVariableIsSet("IKPANEL_WINDOWED")) view.resize(390, 844), view.show();
  else view.showFullScreen();

  // ITOUCH_SCREENSHOT=FILE: the window after 3 s, then quit (checks off the phone).
  const QString shot = qEnvironmentVariable("ITOUCH_SCREENSHOT");
  if (!shot.isEmpty())
    QTimer::singleShot(3000, &view, [&view, shot] {
      // grabToImage: QQuickWindow::grabWindow gives nothing on the offscreen platform.
      QSharedPointer<QQuickItemGrabResult> r = view.rootObject()->grabToImage();
      if (!r) return QCoreApplication::quit();
      QObject::connect(r.data(), &QQuickItemGrabResult::ready, [r, shot] {
        r->saveToFile(shot);
        QCoreApplication::quit();
      });
    });

  int rc = app.exec();
  linkThread.quit();
  linkThread.wait();
  return rc;
}
