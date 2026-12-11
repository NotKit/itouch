cmake_minimum_required(VERSION 3.16)
project(ikpanel LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Gui Quick Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse-simple)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl glesv2)

add_executable(ikpanel
  src/main.cpp
  src/panellink.cpp
  src/panelitem.cpp
  src/audiolink.cpp
  src/displaysource.cpp
  src/ios.cpp
  qml/qml.qrc)
target_link_libraries(ikpanel PRIVATE Qt5::Core Qt5::Gui Qt5::Quick Qt5::Network PkgConfig::PULSE PkgConfig::EGL ${CMAKE_DL_LIBS})
install(TARGETS ikpanel RUNTIME DESTINATION bin)
