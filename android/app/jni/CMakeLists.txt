cmake_minimum_required(VERSION 3.22)
project(ngplayer C)
# the repository root (android/app/jni -> three levels up) and the SDL2 sources (not kept in git): -DSDL2_SRC=... or the environment variable SDL2_SRC
get_filename_component(NG "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT SDL2_SRC)
  set(SDL2_SRC "$ENV{SDL2_SRC}")
endif()
if(NOT EXISTS "${SDL2_SRC}/CMakeLists.txt")
  message(FATAL_ERROR "SDL2_SRC must point to the SDL2 2.32 sources")
endif()
if(NOT EXISTS "${NG}/build/version.h")
  execute_process(COMMAND make build/version.h WORKING_DIRECTORY "${NG}")
endif()
add_subdirectory("${SDL2_SRC}" sdl2)
set(SRC
  "${NG}/src/main.c"
  "${NG}/src/gfx_gl.c"
  "${NG}/src/android_glue.c"
  "${NG}/src/song.c"
  "${NG}/src/net.c"
  "${NG}/src/core/replay.c"
  "${NG}/src/core/mod_load.c"
  "${NG}/src/core/s3m_load.c"
  "${NG}/src/core/stm_load.c"
  "${NG}/src/core/ptm_load.c"
  "${NG}/src/core/ult_load.c"
  "${NG}/src/core/s669_load.c"
  "${NG}/src/core/mtm_load.c"
  "${NG}/src/core/asylum_load.c"
  "${NG}/src/core/amf_load.c"
  "${NG}/src/core/dsm_load.c"
  "${NG}/src/core/sfx_load.c"
  "${NG}/src/core/ahx.c"
  "${NG}/src/core/med_load.c"
  "${NG}/src/core/psm_load.c"
  "${NG}/src/core/far_load.c"
  "${NG}/src/core/mdl_load.c"
  "${NG}/src/core/xm_load.c"
  "${NG}/src/core/dbm_load.c"
  "${NG}/src/core/xm_replay.c"
  "${NG}/src/core/it_load.c"
  "${NG}/src/core/dtm_load.c"
  "${NG}/src/core/okt_load.c"
  "${NG}/src/core/tp_common.c"
  "${NG}/src/core/tp_2x3x.c"
  "${NG}/src/core/tp_4x.c"
  "${NG}/src/core/tp_5x6x.c"
  "${NG}/src/core/aon.c"
  "${NG}/src/core/sa.c"
  "${NG}/src/core/fc.c"
  "${NG}/src/core/bp.c"
  "${NG}/src/core/sd1.c"
  "${NG}/src/core/sd2.c"
  "${NG}/src/core/umx.c"
  "${NG}/src/core/gdm_load.c"
  "${NG}/src/core/opl_replay.c"
  "${NG}/src/core/opl/opl3.c"
  "${NG}/src/core/ym7128b/YM7128B_emu.c"
  "${NG}/src/core/adgold.c"
  "${NG}/src/core/a2m_unpack.c"
  "${NG}/src/core/a2m_load.c"
  "${NG}/src/core/a2m_replay.c"
  "${NG}/src/core/herad.c"
  "${NG}/src/core/rad.c"
  "${NG}/src/core/lds.c"
  "${NG}/src/core/it_replay.c"
  "${NG}/src/core/it_unpack.c"
  "${NG}/src/core/period.c"
  "${NG}/src/core/dmf_load.c"
  "${NG}/src/core/dmf_replay.c"
  "${NG}/src/core/tfmx_load.c"
  "${NG}/src/core/tfmx_replay.c"
  "${NG}/src/core/midi.c"
  "${NG}/src/core/midi_hw.c"
  "${NG}/src/core/ml_load.c"
  "${NG}/src/core/ml_tables.c"
  "${NG}/src/core/ml_play.c"
  "${NG}/src/core/ml_effects.c"
  "${NG}/src/core/ml_parteffects.c"
  "${NG}/src/core/ml_waveeffects.c"
  "${NG}/src/core/ml_replay.c"
)
add_library(main SHARED ${SRC})
target_include_directories(main PRIVATE "${NG}/src" "${NG}/src/core" "${NG}/build" "${SDL2_SRC}/include")
target_compile_options(main PRIVATE -w -O2)
target_compile_definitions(main PRIVATE _GNU_SOURCE=1)
target_link_libraries(main SDL2 GLESv3 log android m)
