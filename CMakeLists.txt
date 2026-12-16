cmake_minimum_required(VERSION 3.19)
project(itouch VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# CLICK_MODE: install as the iTouch click (manifest, AppArmor, desktop file, the programs and
# assets from ITOUCH_PREBUILT: gpu/build.sh's and gpu/fetch-idroid.sh's output).
option(CLICK_MODE "Install as a click package" OFF)
set(ITOUCH_PREBUILT "" CACHE PATH "gpu/build.sh + gpu/fetch-idroid.sh output")

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Gui Quick Network)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse-simple)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl glesv2)
# IPAs: minizip reads the archive, libplist its Info.plist; both are bundled into the click.
pkg_check_modules(MINIZIP REQUIRED IMPORTED_TARGET minizip)
pkg_check_modules(PLIST REQUIRED IMPORTED_TARGET libplist-2.0)

add_executable(ikpanel
  src/main.cpp
  src/panellink.cpp
  src/panelitem.cpp
  src/audiolink.cpp
  src/displaysource.cpp
  src/ios.cpp
  src/setup.cpp
  src/firmwaredownload.cpp
  src/firmwareinstall.cpp
  src/ipainstaller.cpp
  qml/qml.qrc)
target_compile_definitions(ikpanel PRIVATE ITOUCH_VERSION="${PROJECT_VERSION}")
target_link_libraries(ikpanel PRIVATE Qt5::Core Qt5::Gui Qt5::Quick Qt5::Network ZLIB::ZLIB
  PkgConfig::PULSE PkgConfig::EGL PkgConfig::MINIZIP PkgConfig::PLIST ${CMAKE_DL_LIBS})

# Beside ikernel: the battery link from sysfs, and netd's DNS protocol on UT's resolver.
add_executable(ikbattery helpers/ikbattery.c)
add_executable(ikdnsproxyd helpers/ikdnsproxyd.c)
target_link_libraries(ikdnsproxyd PRIVATE Threads::Threads)
# The phone's cameras for the guest, Camera2 through libhybris; the stub stands in for the
# phone's libhybris-common.so.1 at link time only.
add_library(hybris-link-stub SHARED helpers/hybris-link-stub.c)
set_target_properties(hybris-link-stub PROPERTIES OUTPUT_NAME hybris-common SOVERSION 1
  LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/hybris-stub)
add_executable(ikcamerad helpers/ikcamerad.c)
target_link_libraries(ikcamerad PRIVATE hybris-link-stub Threads::Threads)

# gpu-host's swapchain over ikpanel's buffers (zero-copy display).
find_path(VULKAN_INCLUDE vulkan/vulkan.h)
if(VULKAN_INCLUDE)
  add_library(VkLayer_ikdisplay MODULE gpu/display-layer/ikdisplay_layer.c)
  target_include_directories(VkLayer_ikdisplay PRIVATE ${VULKAN_INCLUDE})
  target_link_libraries(VkLayer_ikdisplay PRIVATE Threads::Threads)
  set_target_properties(VkLayer_ikdisplay PROPERTIES PREFIX "lib" C_VISIBILITY_PRESET hidden)
else()
  message(WARNING "no vulkan/vulkan.h: the zero-copy display layer is not built")
endif()

if(CLICK_MODE)
  set(GPU_DIR lib/itouch/gpu)
  # The bundled libraries (lib/), which the phone's system may lack.
  set_target_properties(ikpanel PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
  foreach(lib minizip plist-2.0)
    find_library(BUNDLE_${lib} NAMES lib${lib}.so REQUIRED)
    file(REAL_PATH ${BUNDLE_${lib}} real)
    get_filename_component(name ${real} NAME)
    string(REGEX REPLACE "^(lib.+\\.so\\.[0-9]+).*" "\\1" soname ${name})
    install(FILES ${real} DESTINATION lib RENAME ${soname})
  endforeach()
  install(TARGETS ikpanel ikbattery ikdnsproxyd ikcamerad RUNTIME DESTINATION bin)
  if(TARGET VkLayer_ikdisplay)
    install(TARGETS VkLayer_ikdisplay LIBRARY DESTINATION ${GPU_DIR}/layer)
    install(FILES gpu/display-layer/VK_LAYER_UT_ikdisplay.json DESTINATION ${GPU_DIR}/layer)
  endif()
  install(PROGRAMS data/boot.sh data/ios-run.sh DESTINATION share/itouch)
  if(NOT CLICK_ARCH)
    set(CLICK_ARCH arm64)
  endif()
  if(NOT CLICK_FRAMEWORK)
    set(CLICK_FRAMEWORK ubuntu-touch-24.04-1.x)
  endif()
  configure_file(click/manifest.json.in ${CMAKE_CURRENT_BINARY_DIR}/manifest.json @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/manifest.json click/itouch.apparmor click/itouch.desktop
    DESTINATION .)
  install(PROGRAMS click/itouch.sh DESTINATION .)
  install(FILES data/ikpanel.png DESTINATION . RENAME itouch.png)

  if(ITOUCH_PREBUILT)
    install(PROGRAMS ${ITOUCH_PREBUILT}/bin/ikernel ${ITOUCH_PREBUILT}/bin/fwprep DESTINATION bin)
    install(PROGRAMS ${ITOUCH_PREBUILT}/gpu/bin/gpu-host ${ITOUCH_PREBUILT}/gpu/bin/reims-vgpu-compile
      DESTINATION ${GPU_DIR}/bin)
    install(FILES ${ITOUCH_PREBUILT}/gpu/lib/libreims_vgpu.so ${ITOUCH_PREBUILT}/gpu/lib/libvulkan_freedreno.so
      ${ITOUCH_PREBUILT}/gpu/lib/libvulkan_panfrost.so
      DESTINATION ${GPU_DIR}/lib)
    install(DIRECTORY ${ITOUCH_PREBUILT}/assets/ DESTINATION share/itouch/assets USE_SOURCE_PERMISSIONS)
  else()
    message(WARNING "no ITOUCH_PREBUILT: the click lacks ikernel, fwprep and the GPU host")
  endif()

  # The Khronos loader for gpu-host: UT's own libvulkan.so.1 is libhybris', for Android's driver.
  find_library(VULKAN_LOADER NAMES libvulkan.so.1 vulkan)
  if(VULKAN_LOADER)
    file(REAL_PATH ${VULKAN_LOADER} VULKAN_LOADER_REAL)
    install(FILES ${VULKAN_LOADER_REAL} DESTINATION ${GPU_DIR}/lib RENAME libvulkan.so.1)
  else()
    message(WARNING "no libvulkan.so.1 to bundle: the GPU host will not start")
  endif()
else()
  install(TARGETS ikpanel ikbattery ikdnsproxyd ikcamerad RUNTIME DESTINATION bin)
endif()
