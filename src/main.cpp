// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 TheKit <thekit@disroot.org>
// ikpanel: a Lomiri window onto iOS running under ikernel (iDroid) on the same phone.
#include <QGuiApplication>
#include <QQmlContext>
#include <QQuickView>
#include <QThread>

#include "audiolink.h"
#include "displaysource.h"
#include "ios.h"
#include "panelitem.h"
#include "panellink.h"

int main(int argc, char** argv) {
  qputenv("PULSE_PROP", "media.role=multimedia");
  QGuiApplication app(argc, argv);
  // Lomiri matches the surface to the app it launched by this id (the .desktop's name).
  QGuiApplication::setDesktopFileName(qEnvironmentVariable("IKPANEL_APP_ID", QStringLiteral("ikpanel")));
  app.setApplicationName(QStringLiteral("ikpanel"));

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

  qmlRegisterType<PanelItem>("Ikpanel", 1, 0, "Panel");
  QQuickView view;
  view.setColor(Qt::black);
  view.rootContext()->setContextProperty(QStringLiteral("ios"), &ios);
  view.setResizeMode(QQuickView::SizeRootObjectToView);
  view.setSource(QUrl(QStringLiteral("qrc:/Main.qml")));
  if (qEnvironmentVariableIsSet("IKPANEL_WINDOWED")) view.resize(390, 844), view.show();
  else view.showFullScreen();

  int rc = app.exec();
  linkThread.quit();
  linkThread.wait();
  return rc;
}
