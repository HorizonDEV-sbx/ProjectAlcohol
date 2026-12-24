cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Set VITASDK to the VitaSDK folder")
  endif()
endif()

project(dgr_stream C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

# Bubble name and art can be changed for a personal build, for example:
#   cmake -DDGR_BUBBLE_NAME="My game" -DDGR_LIVEAREA_DIR=/path/with/art ..  (same layout as sce_sys)
set(DGR_BUBBLE_NAME "DGR Stream" CACHE STRING "Name shown under the bubble")
set(DGR_LIVEAREA_DIR "${CMAKE_SOURCE_DIR}/sce_sys" CACHE PATH "Folder with icon0.png, pic0.png and livearea/contents/{bg.png,startup.png,quick.png,template.xml}")
set(DGR_TROPHY_FILE "" CACHE FILEPATH "Trophy package made by tools/make_trophies.py, for a personal build")
set(DGR_MENU_DIR "${CMAKE_SOURCE_DIR}/menu" CACHE PATH "Folder with bg.png and title.png of the menu; music.dgm, made by tools/make_menu_music.py, is optional")
option(DGR_TEST_KEYS "Buttons from a file instead of the console, for tests in the emulator" OFF)
set(VITA_TITLEID "DGRS00001")
set(VITA_VERSION "01.00")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wextra")

add_executable(dgr_stream src/main.c src/menu.c src/quick.c src/trophies.c src/video.c src/audio.c src/core/client.c src/core/crypto.c src/core/finder.c src/core/text.c src/core/pair.c)
if(DGR_TEST_KEYS)
  target_compile_definitions(dgr_stream PRIVATE DGR_TEST_KEYS)
endif()
target_link_libraries(dgr_stream
  vita2d opus
  SceVideodec_stub SceNpTrophy_stub SceAudio_stub SceCtrl_stub SceNet_stub SceNetCtl_stub SceSysmodule_stub ScePower_stub
  SceDisplay_stub SceGxm_stub ScePgf_stub ScePvf_stub SceCommonDialog_stub SceAppUtil_stub SceAppMgr_stub SceRtc_stub SceLiveArea_stub
  freetype bz2 png z m pthread)

vita_create_self(dgr_stream.self dgr_stream UNSAFE)
# Packaged by hand: vita_create_vpk() passes these paths unquoted, which breaks on folders with spaces.
set(SFO "${CMAKE_BINARY_DIR}/param.sfo")
set(VPK "${CMAKE_BINARY_DIR}/dgr_stream.vpk")
set(ART_FILES
  "${DGR_LIVEAREA_DIR}/icon0.png"
  "${DGR_LIVEAREA_DIR}/pic0.png"
  "${DGR_LIVEAREA_DIR}/livearea/contents/bg.png"
  "${DGR_LIVEAREA_DIR}/livearea/contents/startup.png"
  "${DGR_LIVEAREA_DIR}/livearea/contents/quick.png"
  "${DGR_LIVEAREA_DIR}/livearea/contents/template.xml")
set(TROPHY_ARGS)
if(DGR_TROPHY_FILE)
  set(TROPHY_ARGS -a "${DGR_TROPHY_FILE}=sce_sys/trophy/${VITA_TITLEID}_00/TROPHY.TRP")
endif()
set(MENU_ARGS)
foreach(f bg.png title.png music.dgm)
  if(EXISTS "${DGR_MENU_DIR}/${f}")
    list(APPEND MENU_ARGS -a "${DGR_MENU_DIR}/${f}=menu/${f}")
    list(APPEND ART_FILES "${DGR_MENU_DIR}/${f}")
  endif()
endforeach()
foreach(f font.ttf OFL.txt)
  list(APPEND MENU_ARGS -a "${CMAKE_SOURCE_DIR}/menu/${f}=menu/${f}")
  list(APPEND ART_FILES "${CMAKE_SOURCE_DIR}/menu/${f}")
endforeach()
add_custom_command(OUTPUT "${VPK}"
  COMMAND "${VITASDK}/bin/vita-mksfoex" -s APP_VER=${VITA_VERSION} -s TITLE_ID=${VITA_TITLEID} "${DGR_BUBBLE_NAME}" "${SFO}"
  COMMAND "${VITASDK}/bin/vita-pack-vpk" -s "${SFO}" -b "${CMAKE_BINARY_DIR}/dgr_stream.self"
    -a "${DGR_LIVEAREA_DIR}/icon0.png=sce_sys/icon0.png"
    -a "${DGR_LIVEAREA_DIR}/pic0.png=sce_sys/pic0.png"
    -a "${DGR_LIVEAREA_DIR}/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png"
    -a "${DGR_LIVEAREA_DIR}/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png"
    -a "${DGR_LIVEAREA_DIR}/livearea/contents/quick.png=sce_sys/livearea/contents/quick.png"
    -a "${DGR_LIVEAREA_DIR}/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml"
    ${MENU_ARGS}
    ${TROPHY_ARGS}
    "${VPK}"
  DEPENDS ${DGR_TROPHY_FILE} dgr_stream.self-self "${CMAKE_BINARY_DIR}/dgr_stream.self" ${ART_FILES}
  VERBATIM)
add_custom_target(dgr_stream_vpk ALL DEPENDS "${VPK}")
