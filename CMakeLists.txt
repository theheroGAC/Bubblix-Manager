cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK")
  endif()
endif()

project(BubblixManager C CXX)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Bubblix Manager")
set(VITA_TITLEID "BBLX00000")
set(VITA_VERSION "01.02")
set(VITA_MKSFOEX_FLAGS "-s AUTHOR=theheroGAC -s PUBTOOLINFO=author=theheroGAC")

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O3 -Wall -Wextra -std=gnu11")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O3 -Wall -Wextra -Wno-psabi -std=gnu++17")

add_executable(bubblix_booter
  plugin/bubblix_booter.c
)
set_target_properties(bubblix_booter PROPERTIES
  LINK_FLAGS "-nostdlib"
)
target_link_libraries(bubblix_booter
  taihen_stub_weak
  SceAppMgr_stub_weak
  SceIofilemgr_stub_weak
  SceKernelModulemgr_stub_weak
  SceKernelThreadMgr_stub_weak
  SceLibKernel_stub_weak
  SceSysmem_stub_weak
  SceLibc_stub_weak
)

add_executable(bubble_stub
  stub/bubble_stub.c
)
target_link_libraries(bubble_stub
  taihen_stub
  SceAppMgr_stub
  SceIofilemgr_stub
  SceKernelThreadMgr_stub
  SceLibKernel_stub
  SceProcessmgr_stub
  SceSysmem_stub
)

add_executable(BubblixManager
  src/main.cpp
  src/i18n.cpp
  src/sfo_writer.cpp
  src/image_utils.cpp
  src/game_parser.cpp
  src/scanner.cpp
  src/settings.cpp
  src/taihen_setup.cpp
  src/bubble_manager.cpp
  src/net_downloader.cpp
  src/tex_cache.cpp
  src/ui.cpp
)
target_link_options(BubblixManager PRIVATE
  -Wl,--wrap=invoke_splashscreen
  -Wl,--wrap=clear_splashscreen
)
target_link_libraries(BubblixManager
  imgui
  vitaGL
  mathneon
  vitashark
  SceShaccCgExt
  SceShaccCg_stub_weak
  taihen_stub
  curl
  ssl
  crypto
  png
  jpeg
  z
  m
  SceAppMgr_stub
  SceAppUtil_stub
  SceCommonDialog_stub
  SceCtrl_stub
  SceDisplay_stub
  SceGxm_stub
  SceHttp_stub
  SceIme_stub
  SceIofilemgr_stub
  SceKernelDmacMgr_stub
  SceKernelModulemgr_stub
  SceKernelThreadMgr_stub
  SceLibKernel_stub
  SceNet_stub
  SceNetCtl_stub
  ScePower_stub
  SceProcessmgr_stub
  ScePromoterUtil_stub_weak
  SceRegistryMgr_stub
  SceRtc_stub
  SceSsl_stub
  SceSysmem_stub
  SceSysmodule_stub
  SceTouch_stub
)

set(VITA_ELF_CREATE_FLAGS "")
set(VITA_MAKE_FSELF_FLAGS "")
vita_create_self(bubble_stub.bin bubble_stub UNSAFE)

set(VITA_ELF_CREATE_FLAGS "")
set(VITA_MAKE_FSELF_FLAGS "")
vita_create_self(eboot.bin BubblixManager UNSAFE)

set(VITA_ELF_CREATE_FLAGS "")
set(VITA_MAKE_FSELF_FLAGS "")
vita_create_self(bubblix_booter.suprx bubblix_booter UNSAFE CONFIG ${CMAKE_CURRENT_SOURCE_DIR}/plugin/exports.yml)

vita_create_vpk(BubblixManager.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE ${CMAKE_CURRENT_BINARY_DIR}/bubblix_booter.suprx bubblix_booter.suprx
  FILE ${CMAKE_CURRENT_BINARY_DIR}/bubble_stub.bin bubble_stub.bin
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png sce_sys/icon0.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/font.ttf assets/font.ttf
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/bubblix_psp.prx assets/bubblix_psp.prx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fallback_icon0.png assets/fallback_icon0.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fallback_bg.png assets/fallback_bg.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fallback_startup.png assets/fallback_startup.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/fallback_bootlogo.png assets/fallback_bootlogo.png
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/adrenaline.bin assets/adrenaline.bin
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/menucolor.bin assets/menucolor.bin
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/adrbubblebooter.suprx assets/abm_v7/adrbubblebooter.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/adrenaline_kernel.skprx assets/abm_v7/adrenaline_kernel.skprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/adrenaline_user.suprx assets/abm_v7/adrenaline_user.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/adrenaline_vsh.suprx assets/abm_v7/adrenaline_vsh.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/bootconv.suprx assets/abm_v7/bootconv.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v7/usbdevice.skprx assets/abm_v7/usbdevice.skprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v8/adrbubblebooter.suprx assets/abm_v8/adrbubblebooter.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v8/adrenaline_kernel.skprx assets/abm_v8/adrenaline_kernel.skprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v8/adrenaline_user.suprx assets/abm_v8/adrenaline_user.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v8/adrenaline_vsh.suprx assets/abm_v8/adrenaline_vsh.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v8/bootconv.suprx assets/abm_v8/bootconv.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v81/adrbubblebooter.suprx assets/abm_v81/adrbubblebooter.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v81/adrenaline_kernel.skprx assets/abm_v81/adrenaline_kernel.skprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v81/adrenaline_user.suprx assets/abm_v81/adrenaline_user.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v81/adrenaline_vsh.suprx assets/abm_v81/adrenaline_vsh.suprx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/abm_v81/bootconv.suprx assets/abm_v81/bootconv.suprx
)

add_dependencies(BubblixManager.vpk-vpk bubblix_booter.suprx-self bubble_stub.bin-self eboot.bin-self)
