# =============================================================================
# MechWarrior 2 (Titanium Trilogy) - static recompilation hosts (32-bit, x86)
#
#   py -3 tools/gamefiles.py disc_image\MW2_TT_1.iso ...    # game/, work/
#   py -3 tools/rebase.py --title MW2 && py -3 tools/catalog.py --title MW2
#   py -3 run_lift.py --title MW2                            # src/recomp/gen/MW2
#   build.cmd                                                # build/mw2.exe
#   build\mw2.exe --run --headless --watchdog 60
#
# One host per title lifted (mw2, gbl, mercs): the three are builds of one
# engine at the same bases, so each gets its own dispatch table.
# =============================================================================
cmake_minimum_required(VERSION 3.20)
project(mechwarrior2 C)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "the host must be 32-bit: use build.cmd (vcvarsall x86)")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "runtime/native32 is MSVC x86 inline assembly")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
# The C runtime linked in: a test VM has no 32-bit VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(PCRECOMP "${CMAKE_SOURCE_DIR}/../tools" CACHE PATH "pcrecomp checkout")
# The lifted C optimised: the sim is the frame rate (33 -> 40 fps at 1920x1080 on the
# RX 6700 testbox), for a minute more of compiling. -DPCRECOMP_GEN_OPT=OFF for quick builds.
set(PCRECOMP_GEN_OPT ON CACHE BOOL "optimise the generated C")
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)
include(${PCRECOMP}/cmake/pcrecomp_gpu3d.cmake)
include(${PCRECOMP}/cmake/pcrecomp_present.cmake)

option(MW2_TRACE "record a ring buffer of lifted function entries" OFF)
set(TITLES MW2 GBL MERCS)
set(LAUNCHER_MW2 MW2WIN.EXE)
set(LAUNCHER_GBL GBLWIN.EXE)
set(LAUNCHER_MERCS MERCSWIN.EXE)
# The sim's GDI-window frame allocation (src/runtime/host.c, shim_HeapAlloc)
set(GDI_ALLOC_MW2 0x10245590u)
set(GDI_ALLOC_GBL 0x10245590u)
set(GDI_ALLOC_MERCS 0x10245490u)
foreach(t ${TITLES})
  if(NOT EXISTS "${CMAKE_SOURCE_DIR}/src/recomp/gen/${t}/recomp_dispatch.c")
    continue()   # not lifted yet
  endif()
  string(TOLOWER ${t} exe)
  add_executable(${exe}
    src/runtime/host.c
    src/runtime/softdd.c
    src/runtime/d3d5.c
    src/runtime/raster.c
    ${PCRECOMP}/runtime/native32/native32.c
    ${PCRECOMP}/runtime/native32/regbox32.c
    ${PCRECOMP}/runtime/recomp32/image_loader.c
    ${PCRECOMP}/runtime/recomp32/recomp_trace.c
  )
  pcrecomp_gen_sources(${exe} DIR "${CMAKE_SOURCE_DIR}/src/recomp/gen/${t}")
  pcrecomp_gpu3d(${exe})   # the remaster's 3D: Direct3D 11 at the window's size
  pcrecomp_present(${exe}) # its window: F10, F11, the ini, the pad
  target_include_directories(${exe} PRIVATE
    src/runtime src/recomp/gen/${t} ${PCRECOMP}/runtime/native32 ${PCRECOMP}/runtime/recomp32)
  target_compile_definitions(${exe} PRIVATE RECOMP_RETADDR=0u _CRT_SECURE_NO_WARNINGS
                             RECOMP_FLAT_MEMORY RECOMP_LOCAL_REGS
                             MW2_TITLE="${t}" MW2_LAUNCHER="${LAUNCHER_${t}}"
                             MW2_GDI_FRAME_ALLOC=${GDI_ALLOC_${t}})
  # Linked high and not relocatable, so 0x00400000 and 0x10000000..0x10680000
  # are free. /NXCOMPAT is load-bearing: a native call into guest code
  # faults, and that fault is the callback trampoline.
  target_link_options(${exe} PRIVATE /BASE:0x60000000 /FIXED:NO /DYNAMICBASE:NO
                      /NXCOMPAT /LARGEADDRESSAWARE /STACK:0x1000000 /MANIFESTUAC:NO /MANIFEST:NO)
  set_source_files_properties(src/runtime/host.c src/runtime/softdd.c src/runtime/d3d5.c src/runtime/raster.c PROPERTIES COMPILE_OPTIONS "/W3")
  target_link_libraries(${exe} PRIVATE user32 gdi32 kernel32 ole32 uuid dxguid winmm advapi32)
  # The output name keeps Windows' compatibility database off the host.
  set_target_properties(${exe} PROPERTIES OUTPUT_NAME ${exe}recomp)
  if(MW2_TRACE)
    target_compile_definitions(${exe} PRIVATE RECOMP_TRACE=1)
  endif()
endforeach()
