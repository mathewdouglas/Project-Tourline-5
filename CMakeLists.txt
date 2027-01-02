cmake_minimum_required(VERSION 3.20)
project(gt5p_recompiled
    VERSION 0.9.2
    DESCRIPTION "Gran Turismo 5 Prologue - Static Recompilation for PC"
    LANGUAGES C CXX
)

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Use this checkout's private mixed-route profile for ordinary 01.04 builds.
# Explicit compiler launchers (instrumentation and clean releases) take precedence.
include(cmake/LocalPGO.cmake)

# =============================================================================
# ps3recomp runtime
# =============================================================================
set(PS3RECOMP_DIR "${CMAKE_SOURCE_DIR}/../ps3recomp-tourline5" CACHE PATH "Path to ps3recomp")

if(NOT EXISTS "${PS3RECOMP_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "ps3recomp not found at ${PS3RECOMP_DIR}\n"
        "Prepare the pinned GT5 runtime with: python scripts/setup_runtime.py\n"
        "Clone it from https://github.com/sp00nznet/ps3recomp\n"
        "Or set -DPS3RECOMP_DIR=/path/to/ps3recomp")
endif()

# FFmpeg decodes the title's movies (PAMF: H.264 and ATRAC3plus). Its DLLs
# are loaded at run time; scripts/get_ffmpeg.ps1 fetches headers and DLLs into
# third_party/ffmpeg (gitignored). Without them movies play black and silent.
set(GT5P_FFMPEG_DIR "${CMAKE_SOURCE_DIR}/third_party/ffmpeg")
if(EXISTS "${GT5P_FFMPEG_DIR}/include/libavcodec/avcodec.h")
    set(PS3RECOMP_FFMPEG_INCLUDE "${GT5P_FFMPEG_DIR}/include")
endif()

# OpenXR headers for opt-in VR (GT5P_VR=1). scripts/get_openxr.py fetches them
# into third_party/openxr (gitignored). Without them the VR backend is a stub.
set(GT5P_OPENXR_DIR "${CMAKE_SOURCE_DIR}/third_party/openxr")
if(EXISTS "${GT5P_OPENXR_DIR}/include/openxr/openxr.h")
    set(PS3RECOMP_OPENXR_INCLUDE "${GT5P_OPENXR_DIR}/include")
endif()

# GT5 draws with the Direct3D 12 backend; the runtime's other renderers stay out of the build.
set(PS3RECOMP_RSX_D3D12_ONLY ON CACHE BOOL "Leave the runtime's other renderers out")
add_subdirectory(${PS3RECOMP_DIR} ps3recomp EXCLUDE_FROM_ALL)

# =============================================================================
# Game build
# =============================================================================
# Addresses and boot settings belong to one executable. They are read from
# config/targets.json, the same file the scripts use (scripts/target.py).
set(GT5P_TARGET "BCUS98114-v104" CACHE STRING "Title id of the build in input/EMAIN.ELF")
file(READ "${CMAKE_SOURCE_DIR}/config/targets.json" GT5P_TARGETS_JSON)
string(JSON GT5P_T ERROR_VARIABLE GT5P_T_ERR GET "${GT5P_TARGETS_JSON}" "${GT5P_TARGET}")
if(GT5P_T_ERR)
    message(FATAL_ERROR "GT5P_TARGET=${GT5P_TARGET} is not in config/targets.json")
endif()
string(JSON GT5P_CODE_END     GET "${GT5P_T}" code_end)
# The game's title id, when the target key is not one (BCUS98114-v104 is the
# 01.04 update executable of BCUS98114).
string(JSON GT5P_TITLE ERROR_VARIABLE GT5P_TITLE_ERR GET "${GT5P_T}" title_id)
if(GT5P_TITLE_ERR)
    set(GT5P_TITLE "${GT5P_TARGET}")
endif()
string(JSON GT5P_EXE_NAME     ERROR_VARIABLE GT5P_EXE_NAME_ERR GET "${GT5P_T}" exe_name)
if(GT5P_EXE_NAME_ERR)
    set(GT5P_EXE_NAME "gt5p")
endif()
string(JSON GT5P_BOOT_FROM    GET "${GT5P_T}" boot_from)
string(JSON GT5P_HDD_TITLE    GET "${GT5P_T}" hdd_title)
string(JSON GT5P_SPU_REGISTRY GET "${GT5P_T}" spu_registry)
string(JSON GT5P_SYNTH_DONE   GET "${GT5P_T}" spurs_synth_job_done)
# Ticks the DMA-list stall-and-notify interrupt is held off (GT5 Phase 19); absent: 0.
string(JSON GT5P_SN_DEFER ERROR_VARIABLE GT5P_SN_DEFER_ERR GET "${GT5P_T}" spu_sn_defer)
if(GT5P_SN_DEFER_ERR)
    set(GT5P_SN_DEFER 0)
endif()
string(JSON GT5P_GCM_CTRL_BASE GET "${GT5P_T}" gcm_ctrl_base)
# Return address of the title's frame-pacer sleep (Phase 106); absent: none.
string(JSON GT5P_PACER_LR ERROR_VARIABLE GT5P_PACER_LR_ERR GET "${GT5P_T}" frame_pacer_sleep_lr)
if(GT5P_PACER_LR_ERR)
    set(GT5P_PACER_LR "")
endif()
# Screens of a title without .gpb scripts: files that mark them (cellPad
# PAD_MILESTONE_FILES) and which of those start a race load or are a menu
# (backend RSX_SCOPE_LABELS). Measured per executable; absent: none.
string(JSON GT5P_SCREEN_FILES ERROR_VARIABLE GT5P_SCREEN_FILES_ERR GET "${GT5P_T}" screen_files)
if(GT5P_SCREEN_FILES_ERR)
    set(GT5P_SCREEN_FILES "")
endif()
string(JSON GT5P_SCOPE_LABELS ERROR_VARIABLE GT5P_SCOPE_LABELS_ERR GET "${GT5P_T}" scope_labels)
if(GT5P_SCOPE_LABELS_ERR)
    set(GT5P_SCOPE_LABELS "")
endif()
# The settings page's roles for those labels, and the opening movie's label.
string(JSON GT5P_SCREEN_ROLES ERROR_VARIABLE GT5P_SCREEN_ROLES_ERR GET "${GT5P_T}" screen_roles)
if(GT5P_SCREEN_ROLES_ERR)
    set(GT5P_SCREEN_ROLES "")
endif()
string(JSON GT5P_MOVIE_SCREEN ERROR_VARIABLE GT5P_MOVIE_SCREEN_ERR GET "${GT5P_T}" movie_screen)
if(GT5P_MOVIE_SCREEN_ERR)
    set(GT5P_MOVIE_SCREEN "")
endif()
string(JSON GT5P_INSTALL_PROMPT_FILE ERROR_VARIABLE GT5P_INSTALL_PROMPT_FILE_ERR GET "${GT5P_T}" install_prompt_file)
if(GT5P_INSTALL_PROMPT_FILE_ERR)
    set(GT5P_INSTALL_PROMPT_FILE "")
endif()
string(JSON GT5P_ARGV_BASE ERROR_VARIABLE GT5P_ARGV_BASE_ERR GET "${GT5P_T}" argv_base)
if(GT5P_ARGV_BASE_ERR)
    set(GT5P_ARGV_BASE "0x00F00000")
endif()
string(JSON GT5P_TOP_MENU_WORD ERROR_VARIABLE GT5P_TOP_MENU_WORD_ERR GET "${GT5P_T}" top_menu_word)
if(GT5P_TOP_MENU_WORD_ERR)
    set(GT5P_TOP_MENU_WORD "")
endif()
string(JSON GT5P_OPTIONS_WORD ERROR_VARIABLE GT5P_OPTIONS_WORD_ERR GET "${GT5P_T}" options_word)
if(GT5P_OPTIONS_WORD_ERR)
    set(GT5P_OPTIONS_WORD "")
endif()
# vtable of the title's UI project container: the settings page shows its
# Options hint while one holds OptionProject (2.11, any mod); absent: files only.
string(JSON GT5P_PROJECT_VT ERROR_VARIABLE GT5P_PROJECT_VT_ERR GET "${GT5P_T}" options_project_vtable)
if(GT5P_PROJECT_VT_ERR)
    set(GT5P_PROJECT_VT "")
endif()
# vtable of the title's mListBox widget: the settings page finds the race
# pause bar by it (Phase 117); absent: none.
string(JSON GT5P_ASPECT_ADDR ERROR_VARIABLE GT5P_ASPECT_ADDR_ERR GET "${GT5P_T}" aspect_16_9_float)
if(GT5P_ASPECT_ADDR_ERR)
    set(GT5P_ASPECT_ADDR "")
endif()
string(JSON GT5P_UI_ASPECT_ADDR ERROR_VARIABLE GT5P_UI_ASPECT_ADDR_ERR GET "${GT5P_T}" ui_aspect_16_9_float)
if(GT5P_UI_ASPECT_ADDR_ERR)
    set(GT5P_UI_ASPECT_ADDR "")
endif()
string(JSON GT5P_CAM_ASPECT_ADDR ERROR_VARIABLE GT5P_CAM_ASPECT_ADDR_ERR GET "${GT5P_T}" scene_camera_aspect_16_9_float)
if(GT5P_CAM_ASPECT_ADDR_ERR)
    set(GT5P_CAM_ASPECT_ADDR "")
endif()
string(JSON GT5P_LISTBOX_VT ERROR_VARIABLE GT5P_LISTBOX_VT_ERR GET "${GT5P_T}" menu_listbox_vtable)
if(GT5P_LISTBOX_VT_ERR)
    set(GT5P_LISTBOX_VT "")
endif()
# The disc's volume key: addresses of its name string and polynomials in the executable
# (gt5p_disc_shaders.cpp); absent: no disc shader pass.
string(JSON GT5P_VOLUME_KEY ERROR_VARIABLE GT5P_VOLUME_KEY_ERR GET "${GT5P_T}" volume_key)
if(GT5P_VOLUME_KEY_ERR)
    set(GT5P_VOLUME_KEY "")
endif()
# The menu pointer's render context (mRenderContextPS3, gt5p_mouse.cpp); absent: no PC mouse pointer.
string(JSON GT5P_RC_VT ERROR_VARIABLE GT5P_RC_VT_ERR GET "${GT5P_T}" render_context_vtable)
if(GT5P_RC_VT_ERR)
    set(GT5P_RC_VT "")
endif()
# Its field shift from 01.04's layout ("<pointer block>,<drawn position>"); absent: none.
string(JSON GT5P_RC_SHIFT ERROR_VARIABLE GT5P_RC_SHIFT_ERR GET "${GT5P_T}" render_context_shift)
if(GT5P_RC_SHIFT_ERR)
    set(GT5P_RC_SHIFT "")
endif()
# Native hover hooks for mListBox ("rc_render,lb_count,lb_slot,lb_setidx,widget_rect,rc_set_hovered,idx_off", hex).
string(JSON GT5P_MOUSE_SLIDER_DEF ERROR_VARIABLE GT5P_MOUSE_SLIDER_ERR GET "${GT5P_T}" mouse_slider)
if(GT5P_MOUSE_SLIDER_ERR)
    set(GT5P_MOUSE_SLIDER_DEF "")
endif()
string(JSON GT5P_MOUSE_SCALE_DEF ERROR_VARIABLE GT5P_MOUSE_SCALE_ERR GET "${GT5P_T}" mouse_scale)
if(GT5P_MOUSE_SCALE_ERR)
    set(GT5P_MOUSE_SCALE_DEF "")
endif()
string(JSON GT5P_MOUSE_OPTIONS_DEF ERROR_VARIABLE GT5P_MOUSE_OPTIONS_ERR GET "${GT5P_T}" mouse_options)
if(GT5P_MOUSE_OPTIONS_ERR)
    set(GT5P_MOUSE_OPTIONS_DEF "")
endif()
string(JSON GT5P_MOUSE_PHOTO_AT ERROR_VARIABLE GT5P_MOUSE_PHOTO_ERR GET "${GT5P_T}" mouse_photo)
if(GT5P_MOUSE_PHOTO_ERR)
    set(GT5P_MOUSE_PHOTO_AT "")
endif()
string(JSON GT5P_MOUSE_CLIP_DEF ERROR_VARIABLE GT5P_MOUSE_CLIP_ERR GET "${GT5P_T}" mouse_clip)
if(GT5P_MOUSE_CLIP_ERR)
    set(GT5P_MOUSE_CLIP_DEF "")
endif()
string(JSON GT5P_MOUSE_VIEW_DEF ERROR_VARIABLE GT5P_MOUSE_VIEW_ERR GET "${GT5P_T}" mouse_view)
if(GT5P_MOUSE_VIEW_ERR)
    set(GT5P_MOUSE_VIEW_DEF "")
endif()
string(JSON GT5P_MOUSE_LB_HOOKS_DEF ERROR_VARIABLE GT5P_MOUSE_LB_HOOKS_ERR GET "${GT5P_T}" mouse_lb_hooks)
if(GT5P_MOUSE_LB_HOOKS_ERR)
    set(GT5P_MOUSE_LB_HOOKS_DEF "")
endif()
# Where those objects live (the guest heap); absent: the settings page's default.
string(JSON GT5P_LISTBOX_RANGE ERROR_VARIABLE GT5P_LISTBOX_RANGE_ERR GET "${GT5P_T}" menu_listbox_range)
if(GT5P_LISTBOX_RANGE_ERR)
    set(GT5P_LISTBOX_RANGE "")
endif()
string(JSON GT5P_CHASE_CAM_BSS ERROR_VARIABLE GT5P_CHASE_CAM_BSS_ERR GET "${GT5P_T}" chase_cam_bss)
if(GT5P_CHASE_CAM_BSS_ERR)
    set(GT5P_CHASE_CAM_BSS "0")
endif()
string(JSON GT5P_MOTION_BLUR_FN ERROR_VARIABLE GT5P_MOTION_BLUR_FN_ERR GET "${GT5P_T}" motion_blur_fn)
if(GT5P_MOTION_BLUR_FN_ERR)
    set(GT5P_MOTION_BLUR_FN "0")
endif()
string(JSON GT5P_DEFOCUS_FN ERROR_VARIABLE GT5P_DEFOCUS_FN_ERR GET "${GT5P_T}" defocus_fn)
if(GT5P_DEFOCUS_FN_ERR)
    set(GT5P_DEFOCUS_FN "0")
endif()
string(JSON GT5P_CHASE_CAM_V211 ERROR_VARIABLE GT5P_CHASE_CAM_V211_ERR GET "${GT5P_T}" chase_cam_v211)
if(GT5P_CHASE_CAM_V211_ERR OR NOT GT5P_CHASE_CAM_V211)
    set(GT5P_CHASE_CAM_V211 0)
else()
    set(GT5P_CHASE_CAM_V211 1)
endif()
# The AI driver's functions and one field (src/gt5p_ai_driver.cpp); absent: no AI driver.
set(GT5P_AI_DRIVER_ADDRS "")
string(JSON GT5P_AI_DRIVER_N ERROR_VARIABLE GT5P_AI_DRIVER_ERR LENGTH "${GT5P_T}" ai_driver_fns)
if(NOT GT5P_AI_DRIVER_ERR AND GT5P_AI_DRIVER_N EQUAL 5)
    foreach(i RANGE 4)
        string(JSON fn GET "${GT5P_T}" ai_driver_fns ${i})
        list(APPEND GT5P_AI_DRIVER_ADDRS "${fn}u")
    endforeach()
    list(JOIN GT5P_AI_DRIVER_ADDRS "," GT5P_AI_DRIVER_ADDRS)
else()
    set(GT5P_AI_DRIVER_ADDRS "0,0,0,0,0")
endif()
# The player's car (src/gt5p_cardata.cpp): three vptrs, the driver's getter and its field, and the two
# offsets that differ between versions. scripts/diag/car_data_layout.py finds them. Absent: no car data.
set(GT5P_CAR_DATA_ADDRS "")
string(JSON GT5P_CAR_DATA_N ERROR_VARIABLE GT5P_CAR_DATA_ERR LENGTH "${GT5P_T}" car_data)
if(NOT GT5P_CAR_DATA_ERR AND GT5P_CAR_DATA_N EQUAL 7)
    foreach(i RANGE 6)
        string(JSON fn GET "${GT5P_T}" car_data ${i})
        list(APPEND GT5P_CAR_DATA_ADDRS "${fn}u")
    endforeach()
    list(JOIN GT5P_CAR_DATA_ADDRS "," GT5P_CAR_DATA_ADDRS)
else()
    set(GT5P_CAR_DATA_ADDRS "0,0,0,0,0,0,0")
endif()
# Waits and limits sized for a PS3 (src/gt5p_guest_timing.cpp): the application object's pointer, the pure
# virtual call, the logos' step and wait, seven "is it loaded" script functions, checkIn, requestLoadingCourse, exitCourse, the size of the drawing commands' memory,
# the script's and the race's own setting of the frame rate, six "step this animation" functions (0: none), the page
# context's seconds since the last picture (an offset) and mRootTransition's vtable. Absent: nothing is changed.
set(GT5P_GUEST_TIMING_ADDRS "")
string(JSON GT5P_GUEST_TIMING_N ERROR_VARIABLE GT5P_GUEST_TIMING_ERR LENGTH "${GT5P_T}" guest_timing)
if(NOT GT5P_GUEST_TIMING_ERR AND GT5P_GUEST_TIMING_N EQUAL 25)
    foreach(i RANGE 24)
        string(JSON fn GET "${GT5P_T}" guest_timing ${i})
        list(APPEND GT5P_GUEST_TIMING_ADDRS "${fn}u")
    endforeach()
    list(JOIN GT5P_GUEST_TIMING_ADDRS "," GT5P_GUEST_TIMING_ADDRS)
else()
    set(GT5P_GUEST_TIMING_ADDRS "0")
endif()
# The car geometry's early start (src/gt5p_early_geometry.cpp): where the frame loop waits for the frame before (two
# return addresses), where the hand-over starts the jobs (a return address), and the function that does.
set(GT5P_EARLY_GEOMETRY_ADDRS "0")
string(JSON GT5P_EARLY_GEOMETRY_N ERROR_VARIABLE GT5P_EARLY_GEOMETRY_ERR LENGTH "${GT5P_T}" early_geometry)
if(NOT GT5P_EARLY_GEOMETRY_ERR AND GT5P_EARLY_GEOMETRY_N EQUAL 6)
    set(GT5P_EARLY_GEOMETRY_ADDRS "")
    foreach(i RANGE 5)
        string(JSON fn GET "${GT5P_T}" early_geometry ${i})
        list(APPEND GT5P_EARLY_GEOMETRY_ADDRS "${fn}u")
    endforeach()
    list(JOIN GT5P_EARLY_GEOMETRY_ADDRS "," GT5P_EARLY_GEOMETRY_ADDRS)
endif()
string(JSON GT5P_SYNCWAIT_LR ERROR_VARIABLE GT5P_SYNCWAIT_LR_ERR GET "${GT5P_T}" usleep_sync_lr)
if(GT5P_SYNCWAIT_LR_ERR OR GT5P_SYNCWAIT_LR STREQUAL "")
    set(GT5P_SYNCWAIT_LR "0")
endif()
message(STATUS "game build: ${GT5P_TARGET} (code end ${GT5P_CODE_END}, boot_from=${GT5P_BOOT_FROM})")

# =============================================================================
# Lifted PPU code
# =============================================================================
set(GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated")

file(GLOB GENERATED_SOURCES CONFIGURE_DEPENDS "${GENERATED_DIR}/ppu_recomp_*.cpp")
if(NOT GENERATED_SOURCES)
    message(FATAL_ERROR
        "No lifted sources in ${GENERATED_DIR}/.\n"
        "Run the pipeline first -- see the Building section of README.md.")
endif()
list(LENGTH GENERATED_SOURCES N_CHUNKS)
message(STATUS "lifted PPU chunks: ${N_CHUNKS}")

# Rewrite lifted PPU code before compilation for register promotion, dead CR
# elimination, [[clang::musttail]] tail calls, and fast page-flagged stores /
# cached indirect calls (adapted from MormonFTP-hub/gt5-recomp, MIT).
# OFF builds the lifted chunks as they are, with ppu_vm_inline.h. A PGO profile fits only the setting it was made with.
option(GT5P_PPU_FAST "Rewrite lifted PPU code with scripts/ppu_opt.py" ON)
set(GT5P_PPU_FAST_ACTIVE OFF)
if(GT5P_PPU_FAST AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    find_program(GT5P_PPU_OPT_PYTHON NAMES python python3
        HINTS "${CMAKE_SOURCE_DIR}/.venv/Scripts" "${CMAKE_SOURCE_DIR}/.venv/bin")
    if(GT5P_PPU_OPT_PYTHON AND EXISTS "${CMAKE_SOURCE_DIR}/scripts/ppu_opt.py")
        set(_ppu_fast_dir "${CMAKE_BINARY_DIR}/ppu_fast")
        set(_ppu_fast_in "")
        set(_ppu_fast_out "")
        foreach(_s ${GENERATED_SOURCES})
            get_filename_component(_n "${_s}" NAME)
            if(_n MATCHES "^ppu_recomp_([0-9]+|table)\\.cpp$")
                list(APPEND _ppu_fast_in "${_s}")
                list(APPEND _ppu_fast_out "${_ppu_fast_dir}/${_n}")
            endif()
        endforeach()
        if(_ppu_fast_in)
            set(_ppu_rest ${GENERATED_SOURCES})
            list(REMOVE_ITEM _ppu_rest ${_ppu_fast_in})
            add_custom_command(
                OUTPUT ${_ppu_fast_out} "${_ppu_fast_dir}/ppu_recomp.h"
                COMMAND "${GT5P_PPU_OPT_PYTHON}" "${CMAKE_SOURCE_DIR}/scripts/ppu_opt.py"
                        "${GENERATED_DIR}" "${_ppu_fast_dir}"
                DEPENDS ${_ppu_fast_in} "${GENERATED_DIR}/ppu_recomp.h"
                        "${CMAKE_SOURCE_DIR}/scripts/ppu_opt.py"
                COMMENT "Rewriting lifted PPU code with scripts/ppu_opt.py" VERBATIM
            )
            set(GENERATED_SOURCES ${_ppu_fast_out} ${_ppu_rest})
            set_property(SOURCE ${_ppu_fast_out} APPEND PROPERTY
                COMPILE_DEFINITIONS "PPU_POLL_EA=(${GT5P_GCM_CTRL_BASE}u+0x2008u)")
            set(GT5P_PPU_FAST_ACTIVE ON)
            list(LENGTH _ppu_fast_in _n_fast)
            message(STATUS "lifted PPU chunks: ${_n_fast} files rewritten with ppu_opt.py (-DGT5P_PPU_FAST=OFF to disable)")
        endif()
    endif()
endif()
if(GT5P_PPU_FAST AND NOT GT5P_PPU_FAST_ACTIVE)
    message(WARNING "GT5P_PPU_FAST is on but the lifted PPU code is not rewritten (it needs clang, Python and "
                    "scripts/ppu_opt.py). The game works, only slower on PCs with few CPU cores.")
endif()

# Guest loads and stores inline in the lifted chunks (plan-30fps step 5a).
# ppu_vm_inline.h is force-included ahead of the generated ppu_recomp.h and
# turns each vm_read*/vm_write* call into a range test and a byte-swapped
# access, calling the out-of-line accessor only for the null page, the raw SPU
# registers, the GCM ref register and SPU-reserved lines. VM_INLINE=0 at run
# time sends every access out of line again. Changing this option recompiles
# all the chunks: set CMAKE_BUILD_PARALLEL_LEVEL=4 first.
# On by default since Phase 107: out-of-line accessors were about 65% of the
# race render thread's CPU (14.1 -> 5.8 ms a frame inline). The exe is about
# 176 MB instead of 97. -DGT5P_VM_INLINE=OFF builds the old way.
option(GT5P_VM_INLINE "Inline guest memory access in the lifted PPU code" ON)
if(GT5P_VM_INLINE AND NOT GT5P_PPU_FAST_ACTIVE)
    set(GT5P_VM_INLINE_H "${PS3RECOMP_DIR}/runtime/ppu/ppu_vm_inline.h")
    if(MSVC)
        set_source_files_properties(${GENERATED_SOURCES} PROPERTIES
            COMPILE_OPTIONS "/FI${GT5P_VM_INLINE_H}")
    else()
        set_source_files_properties(${GENERATED_SOURCES} PROPERTIES
            COMPILE_OPTIONS "SHELL:-include ${GT5P_VM_INLINE_H}")
    endif()
    message(STATUS "lifted PPU chunks: guest memory access inline")
endif()
# SSE4.1 for the lifted PPU chunks, as the lifted SPU code already has: the
# AltiVec byte moves (vperm, lvlx, lvrx, lvsl/lvsr) are then byte shuffles
# (runtime/ppu/ppu_vshuf.h) instead of sixteen-step byte loops, and the
# per-lane byte swaps of the vector float ops vectorise. Same results bit for
# bit (scripts/test/ppu_vshuf.py). OFF builds the scalar forms.
option(GT5P_PPU_SSE41 "Build the lifted PPU code with SSE4.1" ON)
if(GT5P_PPU_SSE41 AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    set_property(SOURCE ${GENERATED_SOURCES} APPEND PROPERTY COMPILE_OPTIONS "-msse4.1")
endif()

# The runtime library does not bundle the PPU loader/HLE/VFS translation units;
# each title compiles them so it can supply its own function_table and boot
# harness.
set(PS3RECOMP_PPU_SOURCES
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp"   # vm + guest dispatch + traps
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_hle.cpp"      # NID -> handler dispatch
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_sysprx.cpp"   # boot-critical CRT
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_fs.cpp"       # cellFs VFS
)

# Lifted SPU images. All four of this title's SPURS workloads carry the same
# policy module (the WWS job manager), embedded in EMAIN.ELF rather than loaded
# from a data file -- see src/gen/spu_workloads.c.
option(GT5P_ENABLE_SPU "Compile and register the lifted SPU images" ON)
set(GT5P_SPU_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/spu_lifted" CACHE PATH
    "Lifted SPU source directory (private codegen experiments may override)")
option(GT5P_SPU_CODEGEN_HELPERS "Integer SIMD SPU helpers (OFF for rollback)" ON)
option(GT5P_SPU_SHUFB_OR "Experimental SPU shuffle final OR" OFF)
if(GT5P_ENABLE_SPU AND GT5P_SPU_CODEGEN_HELPERS AND
   NOT EXISTS "${PS3RECOMP_DIR}/runtime/spu/spu_codegen_helpers.h")
    message(FATAL_ERROR "SPU SIMD helpers require the current runtime patch; see docs/spu-codegen.md")
endif()
if(GT5P_ENABLE_SPU AND GT5P_SPU_SHUFB_OR)
    file(READ "${PS3RECOMP_DIR}/runtime/spu/spu_helpers.h" spu_helper_text)
    if(NOT spu_helper_text MATCHES "SPU_SHUFB_OR")
        message(FATAL_ERROR "Shuffle OR requires the private candidate runtime; see docs/spu-codegen.md")
    endif()
endif()
if(GT5P_ENABLE_SPU)
    file(GLOB GT5P_SPU_LIFTED CONFIGURE_DEPENDS
        "${GT5P_SPU_GENERATED_DIR}/*/spu_recomp.c")
    list(LENGTH GT5P_SPU_LIFTED N_SPU)
    message(STATUS "lifted SPU images: ${N_SPU}")
    set(GT5P_SPU_SOURCES "${CMAKE_SOURCE_DIR}/${GT5P_SPU_REGISTRY}" ${GT5P_SPU_LIFTED})
    # The lifted sources include "spu_context.h" relative to the runtime; scope
    # the include to these TUs so the huge PPU chunks keep their cached command.
    set_source_files_properties(${GT5P_SPU_SOURCES} PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu")
    # Native replacements hooked into lifted SPU blocks (scripts/spu_native_patch.py).
    set_source_files_properties(src/gt5p_spu_native.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu")
    # The car render job's triangle loop as native code (jump hook at b0196FF40 0xAF88,
    # spu_native_hooks); its AVX2 code is chosen at run time.
    set_source_files_properties(src/gt5p_native_cull.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu" COMPILE_OPTIONS "-msse4.1")
    # The W4 VM calls lifted functions in the W4 SPU image (byte-identical 0x76FF30204F3B9A9E
    # across 01.04 b0196FF40 and 02.11 b017BD780).
    if(GT5P_TARGET STREQUAL "BCUS98114-v104" OR GT5P_TARGET STREQUAL "BCUS98114-v211")
        if(GT5P_TARGET STREQUAL "BCUS98114-v211")
            set(GT5P_W4_IMG_NAME "b017BD780")
        else()
            set(GT5P_W4_IMG_NAME "b0196FF40")
        endif()
        set(GT5P_NATIVE_W4_SOURCES
            src/gt5p_native_w4_unpack.c
            src/gt5p_native_w4_pack.c
            src/gt5p_native_w4_vm.c
            src/gt5p_native_w4_op2a.c
            src/gt5p_native_w4_geom.c)
        set_source_files_properties(${GT5P_NATIVE_W4_SOURCES} PROPERTIES
            INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu" COMPILE_OPTIONS "-msse4.1"
            COMPILE_DEFINITIONS "SPU_LS_NO_PROBES;SPU_CODEGEN_HELPERS;GT5P_W4_IMG=${GT5P_W4_IMG_NAME}")
    endif()
    set_source_files_properties(src/gt5p_native_eiger.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu" COMPILE_OPTIONS "-msse4.1")
    set_source_files_properties(src/gt5p_native_scene.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu")
    # The job manager's own work (scripts/test/native_wws.py)
    set_source_files_properties(src/gt5p_native_wws.c PROPERTIES
        INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu" COMPILE_OPTIONS "-msse4.1" COMPILE_DEFINITIONS "SPU_LS_NO_PROBES")
    # SSE4.1 for the lifted SPU code only. Its helpers (spu_shufb above all)
    # have a vector form behind __SSE4_1__ and fall back to a byte loop without
    # it; that loop was a sixth of the sound job thread. Any CPU with a D3D12
    # GPU has it.
    option(GT5P_SPU_AVX2 "Build lifted SPU code with AVX2 (bit-exact double-intermediate FMA)" OFF)
    option(GT5P_SPU_FMA  "Build lifted SPU code with hardware AVX2+FMA (opt-in, 1-ULP rounding diff)" OFF)
    if(CMAKE_C_COMPILER_ID MATCHES "Clang")
        if(GT5P_SPU_FMA)
            set_source_files_properties(${GT5P_SPU_LIFTED} PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
        elseif(GT5P_SPU_AVX2)
            set_source_files_properties(${GT5P_SPU_LIFTED} PROPERTIES COMPILE_OPTIONS "-mavx2;-mno-fma")
        else()
            set_source_files_properties(${GT5P_SPU_LIFTED} PROPERTIES COMPILE_OPTIONS "-msse4.1")
        endif()
    endif()
    # The lifted job code without the local-store debug probes (SPU_LS_LOWREAD,
    # the LS watch, SPU_SMC_WATCH, the WWS policy-module probes): every LS
    # access tested them. 1.09-1.13x on the hottest render-job loop (Phase 59).
    # The runtime and interpreter keep them. GT5P_SPU_PROBES=ON restores them
    # in the lifted code too.
    option(GT5P_SPU_PROBES "Keep the local-store debug probes in lifted SPU code" OFF)
    if(NOT GT5P_SPU_PROBES)
        set_source_files_properties(${GT5P_SPU_LIFTED} PROPERTIES COMPILE_DEFINITIONS "SPU_LS_NO_PROBES")
    endif()
else()
    set(GT5P_SPU_SOURCES "")
endif()
if(GT5P_ENABLE_SPU)
    foreach(spu_source IN LISTS GT5P_SPU_LIFTED)
        if(GT5P_SPU_CODEGEN_HELPERS)
            set_property(SOURCE "${spu_source}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_CODEGEN_HELPERS)
        endif()
        if(GT5P_SPU_SHUFB_OR)
            set_property(SOURCE "${spu_source}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_SHUFB_OR)
        endif()
    endforeach()
endif()


add_executable(gt5p
    src/main.cpp
    src/gt5p_present.cpp
    src/gt5p_audio_native.cpp
    src/gt5p_spin.cpp
    src/gt5p_geotrace.cpp
    src/gt5p_framerec.cpp
    src/gt5p_chainrec.cpp
    src/gt5p_w6_fixture.cpp
    src/gt5p_pprof.cpp
    src/gt5p_syncwait.cpp
    src/gt5p_script_error.cpp
    src/gt5p_uifix.cpp
    src/gt5p_spu_native.c
    src/gt5p_native_cull.c
    ${GT5P_NATIVE_W4_SOURCES}
    src/gt5p_native_eiger.c
    src/gt5p_native_scene.c
    src/gt5p_native_wws.c
    src/gt5p_settings.cpp
    src/gt5p_patches.cpp
    src/gt5p_ai_driver.cpp
    src/gt5p_cardata.cpp
    src/gt5p_rt_save.cpp
    src/gt5p_ab.cpp
    src/gt5p_picture.cpp
    src/gt5p_clip.cpp
    src/gt5p_guest_timing.cpp
    src/gt5p_early_geometry.cpp
    src/gt5p_car_gate.cpp
    src/gt5p_camera_keep.cpp
    src/gt5p_unpack.cpp
    src/gt5p_script_patch.cpp
    src/gt5p_script_load.cpp
    src/gt5p_pit.cpp
    src/gt5p_wheels.cpp
    src/gt5p_spray.cpp
    src/gt5p_hud.cpp
    src/gt5p_pacelog.cpp
    src/gt5p_done_watch.cpp
    src/gt5p_unpark.cpp
    src/gt5p_controls.cpp
    src/gt5p_cockpit_fov.cpp
    src/gt5p_free_look.cpp
    src/gt5p_vr.cpp
    src/gt5p_ra.cpp
    src/gt5p_achievements.cpp
    src/gt5p_profview.cpp
    src/gt5p_debug_export.cpp
    src/gt5p_settings_ui.cpp
    src/gt5p_menu_sign.cpp
    src/gt5p_mouse.cpp
    src/gt5p_garage_repair.cpp
    src/gt5p_lod.cpp
    src/gt5p_autodetail.cpp
    src/gt5p_reflect.cpp
    src/gt5p_shaderbusy.cpp
    src/gt5p_disc_shaders.cpp
    src/gt5p_fpshud.cpp
    src/gt5p_glyphs.cpp
    src/gt5p_keymap.cpp
    src/gt5p_longjmp.cpp
    src/gt5p_guest_eh.cpp
    ${GT5P_SPU_SOURCES}
    src/gen/ppu_hle_nids.cpp    # generated: NID -> ps3recomp lib handler
    ${PS3RECOMP_PPU_SOURCES}
    ${GENERATED_SOURCES}
)
set_target_properties(gt5p PROPERTIES OUTPUT_NAME "${GT5P_EXE_NAME}")
# Keep main.cpp's code at the start of .text in profile-guided builds: lld-link's
# call-graph sort put hot renderer/lifted functions there instead, and
# Bitdefender's Gen:Variant.Lazy scores the start of .text (every PGO release
# 0.1.4-0.1.10 was flagged; docs/release-av.md). pgocc.py also compiles
# main.cpp without the profile. Rollback: -DGT5P_PGO_CG_SORT=ON.
option(GT5P_PGO_CG_SORT "lld-link call-graph profile sort (moves main.cpp off the start of .text)" OFF)
if(NOT GT5P_PGO_CG_SORT AND CMAKE_LINKER MATCHES "lld-link")
    target_link_options(gt5p PRIVATE /call-graph-profile-sort:no)
endif()

target_include_directories(gt5p PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/compat      # <dirent.h>/<unistd.h> shims for ppu_fs.cpp
    ${CMAKE_SOURCE_DIR}/generated       # ppu_recomp.h
    ${PS3RECOMP_DIR}/include
    ${PS3RECOMP_DIR}/runtime/ppu
    ${PS3RECOMP_DIR}/runtime/memory
    ${PS3RECOMP_DIR}/runtime/syscalls
)

# Report identity only belongs to the export TU; never invalidate lifted code.
# The release is named by the project version, with the commit beside it:
# `git describe` named a release after the previous tag when the build was made
# before its own tag (0.1.4's reports said v0.1.3-66-...).
execute_process(COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE GT5P_REPORT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git status --porcelain --untracked-files=no
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE GT5P_REPORT_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT GT5P_REPORT_COMMIT)
    set(GT5P_REPORT_COMMIT "unknown")
endif()
if(GT5P_REPORT_DIRTY)
    string(APPEND GT5P_REPORT_COMMIT "-modified")
endif()
set(GT5P_REPORT_REVISION "v${PROJECT_VERSION} (commit ${GT5P_REPORT_COMMIT})")
configure_file(src/gt5p_build_info.h.in gt5p_build_info.h @ONLY)
set_source_files_properties(src/gt5p_debug_export.cpp src/gt5p_present.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")

# Scoped to main.cpp, the only file that reads them. On the whole target, any
# change to one of these recompiles every lifted chunk -- ten files of ~35 MB
# each, enough at once to exhaust memory.
set(GT5P_MAIN_DEFS
    "GT5P_TARGET_KEY=\"${GT5P_TARGET}\""
    "GT5P_TITLE_ID=\"${GT5P_TITLE}\""
    "GT5P_CODE_END=${GT5P_CODE_END}u"
    "GT5P_BOOT_FROM=\"${GT5P_BOOT_FROM}\""
    "GT5P_GCM_CTRL_BASE=${GT5P_GCM_CTRL_BASE}u"
    "GT5P_PACER_LR=\"${GT5P_PACER_LR}\""
    "GT5P_SCREEN_FILES=\"${GT5P_SCREEN_FILES}\""
    "GT5P_SCOPE_LABELS=\"${GT5P_SCOPE_LABELS}\""
    "GT5P_SCREEN_ROLES=\"${GT5P_SCREEN_ROLES}\""
    "GT5P_MOVIE_SCREEN=\"${GT5P_MOVIE_SCREEN}\""
    "GT5P_INSTALL_PROMPT_FILE=\"${GT5P_INSTALL_PROMPT_FILE}\""
    "GT5P_ARGV_BASE=${GT5P_ARGV_BASE}u"
    "GT5P_TOP_MENU_WORD=\"${GT5P_TOP_MENU_WORD}\""
    "GT5P_OPTIONS_WORD=\"${GT5P_OPTIONS_WORD}\""
    "GT5P_PROJECT_VT=\"${GT5P_PROJECT_VT}\""
    "GT5P_LISTBOX_VT=\"${GT5P_LISTBOX_VT}\""
    "GT5P_LISTBOX_RANGE=\"${GT5P_LISTBOX_RANGE}\""
    "GT5P_RC_VT=\"${GT5P_RC_VT}\""
    "GT5P_RC_SHIFT=\"${GT5P_RC_SHIFT}\""
    "GT5P_MOUSE_LB_HOOKS_DEF=\"${GT5P_MOUSE_LB_HOOKS_DEF}\""
    "GT5P_MOUSE_SLIDER_DEF=\"${GT5P_MOUSE_SLIDER_DEF}\""
    "GT5P_MOUSE_SCALE_DEF=\"${GT5P_MOUSE_SCALE_DEF}\""
    "GT5P_MOUSE_PHOTO_DEF=\"${GT5P_MOUSE_PHOTO_AT}\""
    "GT5P_MOUSE_OPTIONS_DEF=\"${GT5P_MOUSE_OPTIONS_DEF}\""
    "GT5P_MOUSE_CLIP_DEF=\"${GT5P_MOUSE_CLIP_DEF}\""
    "GT5P_MOUSE_VIEW_DEF=\"${GT5P_MOUSE_VIEW_DEF}\""
    "GT5P_ASPECT_ADDR=\"${GT5P_ASPECT_ADDR}\""
    "GT5P_UI_ASPECT_ADDR=\"${GT5P_UI_ASPECT_ADDR}\""
    "GT5P_CAM_ASPECT_ADDR=\"${GT5P_CAM_ASPECT_ADDR}\"")
if(GT5P_HDD_TITLE)
    list(APPEND GT5P_MAIN_DEFS "GT5P_HDD_TITLE=1")
endif()
if(GT5P_SYNTH_DONE)
    list(APPEND GT5P_MAIN_DEFS "GT5P_SPURS_SYNTH_DONE=1")
else()
    list(APPEND GT5P_MAIN_DEFS "GT5P_SPURS_SYNTH_DONE=0")
endif()
list(APPEND GT5P_MAIN_DEFS "GT5P_SPU_SN_DEFER=${GT5P_SN_DEFER}")
set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS "${GT5P_MAIN_DEFS}")
# Native controller facts belong to this executable, never to another target.
set(GT5P_CONTROLS_DEFS "")
foreach(key IN ITEMS core vtable get set load save)
    string(JSON value ERROR_VARIABLE missing GET "${GT5P_T}" "controls_${key}")
    if(missing)
        set(value 0)
    endif()
    string(TOUPPER "${key}" upper)
    list(APPEND GT5P_CONTROLS_DEFS "GT5P_CONTROLS_${upper}=${value}u")
endforeach()
set_source_files_properties(src/gt5p_controls.cpp PROPERTIES COMPILE_DEFINITIONS "${GT5P_CONTROLS_DEFS}")
# Cockpit field of view (gt5-recomp port): this executable's in-car camera, checked at boot.
set(GT5P_COCKPIT_DEFS "")
foreach(key IN ITEMS vtable apply_opd apply fovy_code)
    string(JSON value ERROR_VARIABLE missing GET "${GT5P_T}" "cockpit_${key}")
    if(missing)
        set(value 0)
    endif()
    string(TOUPPER "${key}" upper)
    list(APPEND GT5P_COCKPIT_DEFS "GT5P_COCKPIT_${upper}=${value}u")
endforeach()
set_source_files_properties(src/gt5p_cockpit_fov.cpp PROPERTIES COMPILE_DEFINITIONS "${GT5P_COCKPIT_DEFS}")
# Look around with the right stick (gt5-recomp port): this executable's race camera, checked at boot.
set(GT5P_FREE_LOOK_DEFS "")
foreach(key IN ITEMS vtable update_opd update mounts)
    string(JSON value ERROR_VARIABLE missing GET "${GT5P_T}" "free_look_${key}")
    if(missing)
        set(value 0)
    endif()
    string(TOUPPER "${key}" upper)
    list(APPEND GT5P_FREE_LOOK_DEFS "GT5P_FREE_LOOK_${upper}=${value}u")
endforeach()
set_source_files_properties(src/gt5p_free_look.cpp PROPERTIES COMPILE_DEFINITIONS "${GT5P_FREE_LOOK_DEFS}")
# OpenXR VR stereo & 6DoF camera hooks (GT5P_VR=1): this executable's parallax adapter, checked at boot.
set(GT5P_VR_DEFS "")
foreach(key IN ITEMS stereo_flag parallax_vtable parallax_proj_opd parallax_proj parallax_view_opd parallax_view cfg_vtable cfg_proj_opd cfg_proj cfg_view_opd cfg_view driver_vtable driver_slot driver_draw_opd driver_draw driver_enable_off)
    string(JSON value ERROR_VARIABLE missing GET "${GT5P_T}" "vr_${key}")
    if(missing)
        set(value 0)
    endif()
    string(TOUPPER "${key}" upper)
    list(APPEND GT5P_VR_DEFS "GT5P_VR_${upper}=${value}u")
endforeach()
set_source_files_properties(src/gt5p_vr.cpp PROPERTIES
    COMPILE_DEFINITIONS "${GT5P_VR_DEFS}"
    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/libs/video")
# The game's adjustments menu (RA): this executable's race controls, checked at boot.
set(GT5P_RACE_INPUT_DEFS "")
foreach(key IN ITEMS vtable read_opd read)
    string(JSON value ERROR_VARIABLE missing GET "${GT5P_T}" "race_input_${key}")
    if(missing)
        set(value 0)
    endif()
    string(TOUPPER "${key}" upper)
    list(APPEND GT5P_RACE_INPUT_DEFS "GT5P_RACE_INPUT_${upper}=${value}u")
endforeach()
set_source_files_properties(src/gt5p_ra.cpp PROPERTIES COMPILE_DEFINITIONS "${GT5P_RACE_INPUT_DEFS}")
set_source_files_properties(src/gt5p_achievements.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_TITLE_ID=\"${GT5P_TITLE}\";GT5P_ACH_VERSION=\"${PROJECT_VERSION}\"")
set_source_files_properties(src/gt5p_early_geometry.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_EARLY_GEOMETRY_ADDRS=${GT5P_EARLY_GEOMETRY_ADDRS}")
string(JSON GT5P_CAMERA_KEEP_0 ERROR_VARIABLE GT5P_CAMERA_KEEP_ERR GET "${GT5P_T}" camera_keep 0)
if(NOT GT5P_CAMERA_KEEP_ERR)
    string(JSON GT5P_CAMERA_KEEP_1 GET "${GT5P_T}" camera_keep 1)
    string(JSON GT5P_CAMERA_KEEP_2 GET "${GT5P_T}" camera_keep 2)
    set_source_files_properties(src/gt5p_camera_keep.cpp PROPERTIES COMPILE_DEFINITIONS
        "GT5P_CAMERA_KEEP_ADDRS=${GT5P_CAMERA_KEEP_0}u,${GT5P_CAMERA_KEEP_1}u,${GT5P_CAMERA_KEEP_2}u")
endif()
string(JSON GT5P_UNPACK_0 ERROR_VARIABLE GT5P_UNPACK_ERR GET "${GT5P_T}" unpack 0)
if(NOT GT5P_UNPACK_ERR)
    string(JSON GT5P_UNPACK_1 GET "${GT5P_T}" unpack 1)
    string(JSON GT5P_UNPACK_2 GET "${GT5P_T}" unpack 2)
    set_source_files_properties(src/gt5p_unpack.cpp PROPERTIES COMPILE_DEFINITIONS
        "GT5P_UNPACK_ADDRS=${GT5P_UNPACK_0}u,${GT5P_UNPACK_1}u,${GT5P_UNPACK_2}u")
endif()
set(GT5P_SCRIPT_READ_AT "")
foreach(i RANGE 4)
    string(JSON value ERROR_VARIABLE GT5P_SCRIPT_READ_ERR GET "${GT5P_T}" script_read ${i})
    if(GT5P_SCRIPT_READ_ERR)
        break()
    endif()
    list(APPEND GT5P_SCRIPT_READ_AT "${value}u")
endforeach()
if(NOT GT5P_SCRIPT_READ_ERR)
    list(JOIN GT5P_SCRIPT_READ_AT "," GT5P_SCRIPT_READ_AT)
    set_source_files_properties(src/gt5p_script_load.cpp PROPERTIES COMPILE_DEFINITIONS "GT5P_SCRIPT_READ_AT=${GT5P_SCRIPT_READ_AT}")
endif()
set(GT5P_PIT_AT "")
foreach(i RANGE 8)
    string(JSON value ERROR_VARIABLE GT5P_PIT_ERR GET "${GT5P_T}" pit_stop ${i})
    if(NOT GT5P_PIT_ERR)
        list(APPEND GT5P_PIT_AT "${value}u")
    endif()
endforeach()
list(LENGTH GT5P_PIT_AT GT5P_PIT_N)
if(GT5P_PIT_N EQUAL 9)
    list(JOIN GT5P_PIT_AT "," GT5P_PIT_AT)
    set_source_files_properties(src/gt5p_pit.cpp PROPERTIES COMPILE_DEFINITIONS "GT5P_PIT_AT=${GT5P_PIT_AT}")
endif()
set(GT5P_HUD_AT "")
foreach(i RANGE 12)
    string(JSON value ERROR_VARIABLE GT5P_HUD_ERR GET "${GT5P_T}" race_display ${i})
    if(NOT GT5P_HUD_ERR)
        list(APPEND GT5P_HUD_AT "${value}u")
    endif()
endforeach()
list(LENGTH GT5P_HUD_AT GT5P_HUD_N)
if(GT5P_HUD_N EQUAL 13)
    list(JOIN GT5P_HUD_AT "," GT5P_HUD_AT)
    set_source_files_properties(src/gt5p_hud.cpp PROPERTIES COMPILE_DEFINITIONS "GT5P_HUD_AT=${GT5P_HUD_AT}")
endif()
set_source_files_properties(src/gt5p_guest_timing.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_GUEST_TIMING_ADDRS=${GT5P_GUEST_TIMING_ADDRS}")
# Headers shared with the runtime's controller code (pad_car.h, pad_chords.h).
set_property(SOURCE src/gt5p_cardata.cpp src/gt5p_settings_ui.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/libs/input")
set_source_files_properties(src/gt5p_cardata.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_CAR_DATA_ADDRS=${GT5P_CAR_DATA_ADDRS}")
set_source_files_properties(src/gt5p_ai_driver.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_AI_DRIVER_ADDRS=${GT5P_AI_DRIVER_ADDRS}")
set_source_files_properties(src/gt5p_patches.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_CHASE_CAM_BSS=${GT5P_CHASE_CAM_BSS}u;GT5P_CHASE_CAM_V211=${GT5P_CHASE_CAM_V211};GT5P_MOTION_BLUR_FN=${GT5P_MOTION_BLUR_FN}u;GT5P_DEFOCUS_FN=${GT5P_DEFOCUS_FN}u")
set_source_files_properties(src/gt5p_disc_shaders.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_TARGET_KEY=\"${GT5P_TARGET}\";GT5P_VOLUME_KEY=\"${GT5P_VOLUME_KEY}\"")
set_source_files_properties(src/gt5p_syncwait.cpp PROPERTIES COMPILE_DEFINITIONS
    "GT5P_SYNCWAIT_LR=${GT5P_SYNCWAIT_LR}u")

if(GT5P_TITLE STREQUAL "BCUS98114")
    set_source_files_properties(src/gt5p_present.cpp PROPERTIES
        COMPILE_DEFINITIONS "GT5P_DEFAULT_WINDOW_TITLE=\"Gran Turismo 5 (ps3recomp)\"")
endif()
# toml++ (MIT, external/tomlplusplus, v3.4.0) for gt5p_settings.toml. Scoped to
# the one file that uses it, like the definitions above, so adding it does not
# change the lifted chunks' command lines and rebuild them.
set_source_files_properties(src/gt5p_settings.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/external/tomlplusplus")

target_link_libraries(gt5p PRIVATE ps3recomp_runtime)

# Private CPU-specific copies of target-specific audio and profiled render images.
# Derived aliases and lifted source stay under build/; baseline SSE images remain available.
string(JSON GT5P_AUDIO_IMAGES ERROR_VARIABLE GT5P_AUDIO_IMAGES_ERR GET "${GT5P_T}" audio_native_images)
option(GT5P_AUDIO_EXTENDED_ZERO "Fix SPU extended/zero arithmetic in audio images" ON)
option(GT5P_NATIVE_SPU_HOOKS "Native fast blocks in the FMA copies of audio images (audio_native_hooks)" ON)
if(GT5P_ENABLE_SPU AND NOT GT5P_AUDIO_IMAGES_ERR AND WIN32 AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    string(JSON image_count LENGTH "${GT5P_AUDIO_IMAGES}")
    math(EXPR image_last "${image_count} - 1")
    set(audio_images "")
    set(audio_math_images "")
    string(JSON math_images ERROR_VARIABLE math_images_err GET "${GT5P_T}" audio_extended_zero_images)
    # Extended-range recomputation in those images: only where a target's
    # audio needs it (2.11); it costs every float op a lane check.
    string(JSON audio_range ERROR_VARIABLE audio_range_err GET "${GT5P_T}" audio_extended_range)
    set(audio_range_def "GT5P_AUDIO_EXTENDED_RANGE_BUILD=0")
    if(NOT audio_range_err AND audio_range)
        set(audio_range_def "GT5P_AUDIO_EXTENDED_RANGE_BUILD=1")
    endif()
    # audio_extended_range_images: only these images get the range check (2.11:
    # the EQ, j0B07CA3D, which makes the extended values). In every image it
    # doubled the audio job time and the chain underran (482-511 underruns,
    # 39-53% silent in a race); EQ only: 1 underrun, no NaN with scrubbing off.
    # -DGT5P_AUDIO_RANGE_ALL=ON: every audio_extended_zero_images entry, as 0.1.11.
    option(GT5P_AUDIO_RANGE_ALL "Extended-range check in every audio math image" OFF)
    string(JSON audio_range_images ERROR_VARIABLE audio_range_images_err GET "${GT5P_T}" audio_extended_range_images)
    set(audio_range_list "")
    if(NOT audio_range_images_err AND NOT GT5P_AUDIO_RANGE_ALL)
        string(JSON range_count LENGTH "${audio_range_images}")
        math(EXPR range_last "${range_count} - 1")
        foreach(i RANGE ${range_last})
            string(JSON image GET "${audio_range_images}" ${i})
            list(APPEND audio_range_list "${image}")
        endforeach()
    endif()
    # The range define for one image: the target's, narrowed to the list when one is given.
    function(gt5p_audio_range_def image out)
        set(def "${audio_range_def}")
        if(audio_range_list AND NOT image IN_LIST audio_range_list)
            set(def "GT5P_AUDIO_EXTENDED_RANGE_BUILD=0")
        endif()
        set(${out} "${def}" PARENT_SCOPE)
    endfunction()
    if(NOT math_images_err)
        string(JSON math_count LENGTH "${math_images}")
        math(EXPR math_last "${math_count} - 1")
        foreach(i RANGE ${math_last})
            string(JSON image GET "${math_images}" ${i})
            list(APPEND audio_math_images "${image}")
            set_property(SOURCE "${GT5P_SPU_GENERATED_DIR}/${image}/spu_recomp.c"
                APPEND PROPERTY COMPILE_OPTIONS
                "/FI${CMAKE_SOURCE_DIR}/src/gt5p_spu_audio_math.h")
            gt5p_audio_range_def("${image}" image_range_def)
            set_property(SOURCE "${GT5P_SPU_GENERATED_DIR}/${image}/spu_recomp.c"
                APPEND PROPERTY COMPILE_DEFINITIONS "GT5P_AUDIO_EXTENDED_ZERO=$<BOOL:${GT5P_AUDIO_EXTENDED_ZERO}>" "${image_range_def}")
        endforeach()
    endif()
    set(audio_manifest "/* Target-specific identities; generated from targets.json. */\n")
    foreach(i RANGE ${image_last})
        string(JSON image GET "${GT5P_AUDIO_IMAGES}" ${i} 0)
        string(JSON fingerprint GET "${GT5P_AUDIO_IMAGES}" ${i} 1)
        string(JSON image_id GET "${GT5P_AUDIO_IMAGES}" ${i} 2)
        list(APPEND audio_images "${image}")
        string(APPEND audio_manifest "AUDIO_IMAGE(${image}, ${fingerprint}ULL, ${image_id})\n")
    endforeach()
    string(JSON spu_images ERROR_VARIABLE spu_images_err GET "${GT5P_T}" spu_fma_images)
    if(NOT spu_images_err)
        string(JSON spu_count LENGTH "${spu_images}")
        math(EXPR spu_last "${spu_count} - 1")
        foreach(i RANGE ${spu_last})
            string(JSON image GET "${spu_images}" ${i} 0)
            string(JSON fingerprint GET "${spu_images}" ${i} 1)
            string(JSON image_id GET "${spu_images}" ${i} 2)
            string(JSON ea GET "${spu_images}" ${i} 3)
            string(JSON span GET "${spu_images}" ${i} 4)
            list(APPEND audio_images "${image}")
            string(APPEND audio_manifest "SPU_IMAGE(${image}, ${fingerprint}ULL, ${image_id}, ${ea}, ${span})\n")
        endforeach()
    endif()
    set(GT5P_AUDIO_NATIVE_AVAILABLE TRUE)
    foreach(image IN LISTS audio_images)
        set(image_dir "${GT5P_SPU_GENERATED_DIR}/${image}")
        if(NOT EXISTS "${image_dir}/spu_recomp.c" OR NOT EXISTS "${image_dir}/spu_recomp.h")
            set(GT5P_AUDIO_NATIVE_AVAILABLE FALSE)
        endif()
    endforeach()
    if(GT5P_AUDIO_NATIVE_AVAILABLE)
        file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/gt5p_audio_images.inc" CONTENT "${audio_manifest}" @ONLY)
        foreach(image IN LISTS audio_images)
            set(image_dir "${GT5P_SPU_GENERATED_DIR}/${image}")
            file(READ "${image_dir}/spu_recomp.h" image_header)
            string(REGEX MATCHALL "gt5p_${image}_[A-Za-z0-9_]+" image_symbols "${image_header}")
            list(REMOVE_DUPLICATES image_symbols)
            set(wrapper "#define spu_register_function gt5p_audio_register_function\n")
            foreach(sym IN LISTS image_symbols)
                string(REPLACE "gt5p_" "gt5p_audio_" alternate "${sym}")
                string(APPEND wrapper "#define ${sym} ${alternate}\n")
            endforeach()
            # Native fast blocks for this image (audio_native_hooks in
            # config/targets.json; GT5P_NATIVE_SPU_HOOKS=OFF builds none): the
            # FMA copy is compiled from a copy of the lifted file in which the
            # hooked definitions are renamed ..._orig, and the native source
            # defines the original names, so lifted callers and the registry
            # reach it. The portable copy is never hooked.
            set(hook_source "")
            set(hook_functions "")
            if(GT5P_NATIVE_SPU_HOOKS)
                string(JSON n_hooks ERROR_VARIABLE hooks_err LENGTH "${GT5P_T}" audio_native_hooks)
                if(NOT hooks_err AND n_hooks GREATER 0)
                    math(EXPR last_hook "${n_hooks} - 1")
                    foreach(h RANGE ${last_hook})
                        string(JSON hook_image GET "${GT5P_T}" audio_native_hooks ${h} 0)
                        if(hook_image STREQUAL image)
                            string(JSON hook_source GET "${GT5P_T}" audio_native_hooks ${h} 1)
                            string(JSON n_fn LENGTH "${GT5P_T}" audio_native_hooks ${h} 2)
                            math(EXPR last_fn "${n_fn} - 1")
                            foreach(f RANGE ${last_fn})
                                string(JSON fn GET "${GT5P_T}" audio_native_hooks ${h} 2 ${f})
                                list(APPEND hook_functions "${fn}")
                            endforeach()
                        endif()
                    endforeach()
                endif()
            endif()
            if(hook_source)
                file(READ "${image_dir}/spu_recomp.c" hooked_text)
                foreach(fn IN LISTS hook_functions)
                    set(def "void gt5p_${image}_spu_func_${fn}(spu_context* ctx) {")
                    string(FIND "${hooked_text}" "${def}" at)
                    if(at LESS 0)
                        message(FATAL_ERROR "audio_native_hooks: ${image} has no lifted function ${fn} (re-lift?)")
                    endif()
                    string(REPLACE "${def}" "void gt5p_${image}_spu_func_${fn}_orig(spu_context* ctx) {" hooked_text "${hooked_text}")
                    string(APPEND wrapper "#define gt5p_${image}_spu_func_${fn}_orig gt5p_audio_${image}_spu_func_${fn}_orig\n")
                endforeach()
                file(WRITE "${CMAKE_BINARY_DIR}/hooked_${image}.c.tmp" "${hooked_text}")
                configure_file("${CMAKE_BINARY_DIR}/hooked_${image}.c.tmp" "${CMAKE_BINARY_DIR}/hooked_${image}.c" COPYONLY)
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${image_dir}/spu_recomp.c")
                string(APPEND wrapper "#include \"${CMAKE_BINARY_DIR}/hooked_${image}.c\"\n")
                set(hook_native "${CMAKE_SOURCE_DIR}/${hook_source}")
                target_sources(gt5p PRIVATE "${hook_native}")
                set_source_files_properties("${hook_native}" PROPERTIES
                    COMPILE_OPTIONS "-msse4.1;-mfma"
                    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu;${image_dir}")
                set_property(SOURCE "${hook_native}" APPEND PROPERTY
                    COMPILE_DEFINITIONS "GT5P_AUDIO_IMAGE_${image}")
                if(NOT GT5P_SPU_PROBES)
                    set_property(SOURCE "${hook_native}" APPEND PROPERTY COMPILE_DEFINITIONS "SPU_LS_NO_PROBES")
                endif()
                message(STATUS "audio image ${image}: native hooks ${hook_functions} (${hook_source})")
            else()
                string(APPEND wrapper "#include \"${image_dir}/spu_recomp.c\"\n")
            endif()
            set(native_source "${CMAKE_BINARY_DIR}/audio_native_${image}.c")
            file(CONFIGURE OUTPUT "${native_source}" CONTENT "${wrapper}" @ONLY)
            target_sources(gt5p PRIVATE "${native_source}")
            if(GT5P_SPU_CODEGEN_HELPERS)
                set_property(SOURCE "${native_source}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_CODEGEN_HELPERS)
            endif()
            if(GT5P_SPU_SHUFB_OR)
                set_property(SOURCE "${native_source}" APPEND PROPERTY COMPILE_DEFINITIONS SPU_SHUFB_OR)
            endif()
            set_source_files_properties("${native_source}" PROPERTIES
                COMPILE_OPTIONS "-msse4.1;-mfma"
                INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu;${image_dir}")
            if(NOT GT5P_SPU_PROBES)
                set_property(SOURCE "${native_source}" APPEND PROPERTY COMPILE_DEFINITIONS "SPU_LS_NO_PROBES")
            endif()
            if(image IN_LIST audio_math_images)
                # Both portable and FMA aliases need the same semantics. The
                # forced include runs before generated relative helper paths.
                # Render images sharing this native-build loop are excluded.
                set_property(SOURCE "${native_source}"
                    APPEND PROPERTY COMPILE_OPTIONS
                    "/FI${CMAKE_SOURCE_DIR}/src/gt5p_spu_audio_math.h")
                gt5p_audio_range_def("${image}" image_range_def)
                set_property(SOURCE "${native_source}" APPEND PROPERTY COMPILE_DEFINITIONS
                    "GT5P_AUDIO_EXTENDED_ZERO=$<BOOL:${GT5P_AUDIO_EXTENDED_ZERO}>" "${image_range_def}")
            endif()
        endforeach()
        set_source_files_properties(src/gt5p_audio_native.cpp PROPERTIES
            COMPILE_DEFINITIONS "GT5P_HAVE_AUDIO_NATIVE=1"
            INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu;${CMAKE_BINARY_DIR}")
    endif()
endif()

if(WIN32)
    enable_language(RC)
    configure_file(src/pt5.rc.in "${CMAKE_CURRENT_BINARY_DIR}/pt5.rc" @ONLY)
    target_sources(gt5p PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/pt5.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/pt5.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/branding/pt5.ico;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Text.ttf;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Medium.ttf;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Title.ttf")
    if(GT5P_TARGET STREQUAL "BCUS98114-v104" OR GT5P_TARGET STREQUAL "BCUS98114-v211")
        file(READ "${CMAKE_SOURCE_DIR}/config/pt5-player.json" PT5_PLAYER)
        string(JSON PT5_ELF_SHA256 GET "${PT5_PLAYER}" elf_sha256)
        string(JSON PT5_ELF_BYTES GET "${PT5_PLAYER}" elf_bytes)
        string(JSON PT5_ELF_211_SHA256 GET "${PT5_PLAYER}" targets BCUS98114-v211 elf_sha256)
        string(JSON PT5_ELF_211_BYTES GET "${PT5_PLAYER}" targets BCUS98114-v211 elf_bytes)
        string(JSON PT5_DISC_PKG_SHA256 GET "${PT5_PLAYER}" disc_pkg_sha256)
        string(JSON PT5_DISC_PKG_BYTES GET "${PT5_PLAYER}" disc_pkg_bytes)
        string(JSON PT5_DISC_PKG_INSTALLED_FILES GET "${PT5_PLAYER}" disc_pkg_installed_files)
        string(JSON PT5_DISC_PKG_INSTALLED_BYTES GET "${PT5_PLAYER}" disc_pkg_installed_bytes)
        string(JSON PT5_RPCS3_URL GET "${PT5_PLAYER}" rpcs3_url)
        string(JSON PT5_RPCS3_SHA256 GET "${PT5_PLAYER}" rpcs3_sha256)
        string(JSON PT5_RPCS3_BYTES GET "${PT5_PLAYER}" rpcs3_bytes)
        string(JSON PT5_SEVENZIP_URL GET "${PT5_PLAYER}" sevenzip_url)
        string(JSON PT5_SEVENZIP_SHA256 GET "${PT5_PLAYER}" sevenzip_sha256)
        string(JSON PT5_SEVENZIP_BYTES GET "${PT5_PLAYER}" sevenzip_bytes)
        # Optional fallback addresses for the same pinned files ('|'-joined; launcher.cpp pinned_file).
        foreach(kind RPCS3 SEVENZIP)
            string(TOLOWER "${kind}" key)
            set(PT5_${kind}_MIRRORS "")
            string(JSON n ERROR_VARIABLE missing LENGTH "${PT5_PLAYER}" ${key}_mirror_urls)
            if(NOT missing AND n GREATER 0)
                math(EXPR last "${n} - 1")
                foreach(i RANGE ${last})
                    string(JSON u GET "${PT5_PLAYER}" ${key}_mirror_urls ${i})
                    if(PT5_${kind}_MIRRORS)
                        string(APPEND PT5_${kind}_MIRRORS "|")
                    endif()
                    string(APPEND PT5_${kind}_MIRRORS "${u}")
                endforeach()
            endif()
        endforeach()
        # Where the launcher's crash report opens a new issue (launcher/crash_report.h).
        set(PT5_ISSUES_URL "https://github.com/mathewdouglas/Project-Tourline-5/issues/new"
            CACHE STRING "New-issue page the crash report opens")
        # Where the launcher looks for a newer release, and the page its notice opens (launcher/update_check.h).
        # An empty PT5_UPDATE_API builds a launcher that never checks.
        set(PT5_UPDATE_API "https://api.github.com/repos/mathewdouglas/Project-Tourline-5/releases/latest"
            CACHE STRING "Newest-release address the launcher checks")
        set(PT5_RELEASES_URL "https://github.com/mathewdouglas/Project-Tourline-5/releases/latest"
            CACHE STRING "Download page the update notice opens")
        configure_file(launcher/pt5_launcher_config.h.in pt5_launcher_config.h @ONLY)
        configure_file(launcher/launcher.rc.in pt5_launcher.rc @ONLY)
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/pt5_launcher.rc" PROPERTIES
            OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/assets/branding/pt5.ico;${CMAKE_SOURCE_DIR}/launcher/launcher.manifest;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Text.ttf;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Medium.ttf;${CMAKE_SOURCE_DIR}/launcher/fonts/Archivo-Title.ttf")
        # The window (launcher/ui) shows and saves the same settings file as the game's F1 page.
        add_executable(pt5_launcher WIN32 launcher/launcher.cpp launcher/ui/ui.cpp src/gt5p_settings.cpp src/gt5p_keymap.cpp "${CMAKE_CURRENT_BINARY_DIR}/pt5_launcher.rc")
        set_target_properties(pt5_launcher PROPERTIES OUTPUT_NAME "tourline5")
        target_include_directories(pt5_launcher PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${CMAKE_SOURCE_DIR}/external/tomlplusplus")
        target_compile_definitions(pt5_launcher PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601 _CRT_SECURE_NO_WARNINGS)
        target_compile_options(pt5_launcher PRIVATE /EHsc /utf-8)
        target_link_options(pt5_launcher PRIVATE /MANIFEST:NO)
        target_link_libraries(pt5_launcher PRIVATE shell32 ole32 oleaut32 comctl32 bcrypt uuid user32 winhttp)
        add_custom_target(pt5_player_files ALL
            COMMAND ${CMAKE_COMMAND} "-DPT5_ENGINE=$<TARGET_FILE:gt5p>" "-DPT5_TARGET=${GT5P_TARGET}" "-DPT5_DEST=$<TARGET_FILE_DIR:gt5p>"
                "-DPT5_SOURCE=${CMAKE_SOURCE_DIR}" -P "${CMAKE_SOURCE_DIR}/scripts/stage_player.cmake"
            DEPENDS gt5p pt5_launcher VERBATIM)
    endif()
    target_link_libraries(gt5p PRIVATE
        ws2_32 xinput ole32 bcrypt shell32
        d3d12 dxgi dxguid d3dcompiler)
    # Optional pinned compiler/validator pair; missing files select FXC at startup.
    # An ALL target copies dependencies even when the executable is up to date.
    set(GT5P_DXC_DIR "${CMAKE_SOURCE_DIR}/third_party/dxc")
    if(EXISTS "${GT5P_DXC_DIR}/dxcompiler.dll" AND EXISTS "${GT5P_DXC_DIR}/dxil.dll")
        add_custom_target(gt5p_dxc ALL
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:gt5p>/licenses/dxc"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_DXC_DIR}/dxcompiler.dll" "${GT5P_DXC_DIR}/dxil.dll" "$<TARGET_FILE_DIR:gt5p>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_DXC_DIR}/LICENSE-LLVM.txt" "${GT5P_DXC_DIR}/LICENSE-MIT.txt"
                "${GT5P_DXC_DIR}/LICENSE-MS.txt" "${GT5P_DXC_DIR}/VERSION.txt"
                "$<TARGET_FILE_DIR:gt5p>/licenses/dxc")
        add_dependencies(gt5p gt5p_dxc)
    endif()
    # Optional NVIDIA DLSS/DLAA plug-in (pt5_upscale_dlss.dll). Built only when
    # the NVIDIA DLSS SDK is present under third_party/dlss (gitignored); gt5.exe
    # itself has zero compile-time or link-time dependency on the SDK and loads
    # the plug-in dynamically at run time when RSX_AA is enabled.
    set(GT5P_DLSS_DIR "${CMAKE_SOURCE_DIR}/third_party/dlss")
    if(EXISTS "${GT5P_DLSS_DIR}/include/nvsdk_ngx.h" AND EXISTS "${GT5P_DLSS_DIR}/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib")
        add_library(pt5_upscale_dlss SHARED src/pt5_upscale_dlss.cpp)
        target_include_directories(pt5_upscale_dlss PRIVATE
            "${GT5P_DLSS_DIR}/include"
            "${PS3RECOMP_DIR}/libs/video")
        target_compile_definitions(pt5_upscale_dlss PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(pt5_upscale_dlss PRIVATE /EHsc /utf-8)
        target_link_libraries(pt5_upscale_dlss PRIVATE
            "${GT5P_DLSS_DIR}/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib"
            d3d12 gdi32)
        if(EXISTS "${GT5P_DLSS_DIR}/lib/Windows_x86_64/rel/nvngx_dlss.dll")
            add_custom_command(TARGET pt5_upscale_dlss POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${GT5P_DLSS_DIR}/lib/Windows_x86_64/rel/nvngx_dlss.dll"
                    "$<TARGET_FILE_DIR:pt5_upscale_dlss>/nvngx_dlss.dll")
        endif()
        if(EXISTS "${GT5P_DLSS_DIR}/lib/Windows_x86_64/rel/nvngx_dlssg.dll")
            add_custom_command(TARGET pt5_upscale_dlss POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${GT5P_DLSS_DIR}/lib/Windows_x86_64/rel/nvngx_dlssg.dll"
                    "$<TARGET_FILE_DIR:pt5_upscale_dlss>/nvngx_dlssg.dll")
        endif()
    endif()
    # Optional AMD FSR 3.1 plug-in (pt5_upscale_fsr.dll, RSX_UPSCALER=fsr). Built only
    # when scripts/get_fidelityfx.py has fetched the pinned FidelityFX SDK v1.1.4 files
    # (MIT) into third_party/fidelityfx (gitignored). The plug-in loads AMD's signed
    # amd_fidelityfx_dx12.dll at run time; the build copies it and the licence beside it.
    set(GT5P_FFX_DIR "${CMAKE_SOURCE_DIR}/third_party/fidelityfx")
    if(EXISTS "${GT5P_FFX_DIR}/include/ffx_api/ffx_upscale.h" AND EXISTS "${GT5P_FFX_DIR}/amd_fidelityfx_dx12.dll")
        add_library(pt5_upscale_fsr SHARED src/pt5_upscale_fsr.cpp)
        target_include_directories(pt5_upscale_fsr PRIVATE
            "${GT5P_FFX_DIR}/include"
            "${PS3RECOMP_DIR}/libs/video")
        target_compile_definitions(pt5_upscale_fsr PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(pt5_upscale_fsr PRIVATE /EHsc /utf-8)
        target_link_libraries(pt5_upscale_fsr PRIVATE d3d12 d3dcompiler)
        add_custom_command(TARGET pt5_upscale_fsr POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_FFX_DIR}/amd_fidelityfx_dx12.dll"
                "$<TARGET_FILE_DIR:pt5_upscale_fsr>/amd_fidelityfx_dx12.dll"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pt5_upscale_fsr>/licenses/fidelityfx"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_FFX_DIR}/LICENSE.txt" "${GT5P_FFX_DIR}/VERSION.txt"
                "$<TARGET_FILE_DIR:pt5_upscale_fsr>/licenses/fidelityfx")
    endif()
    # Optional Intel XeSS plug-in (pt5_upscale_xess.dll, RSX_UPSCALER=xess). Built only
    # when scripts/get_xess.py has fetched the pinned Intel XeSS SDK files into
    # third_party/xess (gitignored). The plug-in loads Intel's signed libxess.dll at
    # run time; the build copies it and the licence beside it.
    set(GT5P_XESS_DIR "${CMAKE_SOURCE_DIR}/third_party/xess")
    if(EXISTS "${GT5P_XESS_DIR}/include/xess/xess_d3d12.h" AND EXISTS "${GT5P_XESS_DIR}/libxess.dll")
        add_library(pt5_upscale_xess SHARED src/pt5_upscale_xess.cpp)
        target_include_directories(pt5_upscale_xess PRIVATE
            "${GT5P_XESS_DIR}/include"
            "${PS3RECOMP_DIR}/libs/video")
        target_compile_definitions(pt5_upscale_xess PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_compile_options(pt5_upscale_xess PRIVATE /EHsc /utf-8)
        target_link_libraries(pt5_upscale_xess PRIVATE d3d12 d3dcompiler)
        add_custom_command(TARGET pt5_upscale_xess POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_XESS_DIR}/libxess.dll"
                "$<TARGET_FILE_DIR:pt5_upscale_xess>/libxess.dll"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pt5_upscale_xess>/licenses/xess"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_XESS_DIR}/LICENSE.txt" "${GT5P_XESS_DIR}/third-party-programs.txt" "${GT5P_XESS_DIR}/VERSION.txt"
                "$<TARGET_FILE_DIR:pt5_upscale_xess>/licenses/xess")
    endif()
    # SMAA (RSX_AA=smaa): the renderer reads SMAA.hlsl and its lookup textures from
    # <exe>\smaa at run time. scripts/get_smaa.py fetches the pinned iryoku/smaa files
    # (MIT) into third_party/smaa (gitignored); without them SMAA turns itself off.
    set(GT5P_SMAA_DIR "${CMAKE_SOURCE_DIR}/third_party/smaa")
    if(EXISTS "${GT5P_SMAA_DIR}/SMAA.hlsl" AND EXISTS "${GT5P_SMAA_DIR}/AreaTex.bin")
        add_custom_command(TARGET gt5p POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:gt5p>/smaa"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_SMAA_DIR}/SMAA.hlsl" "${GT5P_SMAA_DIR}/AreaTex.bin" "${GT5P_SMAA_DIR}/SearchTex.bin"
                "$<TARGET_FILE_DIR:gt5p>/smaa"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:gt5p>/licenses/smaa"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GT5P_SMAA_DIR}/LICENSE.txt" "${GT5P_SMAA_DIR}/VERSION.txt"
                "$<TARGET_FILE_DIR:gt5p>/licenses/smaa")
    endif()
    # SDL2.dll is loaded at run time, if present, to read controllers XInput
    # does not know. scripts/get_sdl2.ps1 fetches it into third_party/.
    if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/SDL2.dll")
        add_custom_command(TARGET gt5p POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/third_party/SDL2.dll" "$<TARGET_FILE_DIR:gt5p>/SDL2.dll")
    endif()
    file(GLOB GT5P_FFMPEG_DLLS "${GT5P_FFMPEG_DIR}/bin/*.dll")
    foreach(dll ${GT5P_FFMPEG_DLLS})
        get_filename_component(dll_name "${dll}" NAME)
        add_custom_command(TARGET gt5p POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:gt5p>/${dll_name}")
    endforeach()
else()
    target_link_libraries(gt5p PRIVATE pthread m)
endif()

# =============================================================================
# Compiler settings
# =============================================================================
if(MSVC)
    target_compile_options(gt5p PRIVATE
        /W3
        /MP          # parallel compilation -- the lifted chunks are ~35 MB each
        /bigobj
        /utf-8
        # noise from generated code
        /wd4244 /wd4267 /wd4146 /wd4305 /wd4018)
    target_compile_definitions(gt5p PRIVATE _CRT_SECURE_NO_WARNINGS)
    # Before every use of a thread's own variable the compiler puts a check, with a call behind it, for DLLs that are
    # loaded into threads already running. A program's threads all start with their variables set up, and none of ours
    # is made by code. The lifted SPU programs had 31,500 of these checks, one or two at each step from block to block,
    # and behind a possible call the compiler reads everything from memory again. The upscaler DLLs keep them.
    # -DGT5P_TLS_GUARDS=ON: as before.
    option(GT5P_TLS_GUARDS "Check a thread's variables before every use, as a DLL needs it" OFF)
    if(NOT GT5P_TLS_GUARDS AND CMAKE_C_COMPILER_ID MATCHES "Clang")
        target_compile_options(gt5p PRIVATE /Zc:tlsGuards-)
        target_compile_options(ps3recomp_runtime PRIVATE /Zc:tlsGuards-)
    endif()
else()
    target_compile_options(gt5p PRIVATE
        -Wall
        -Wno-unused-variable -Wno-unused-function
        -Wno-sign-compare -Wno-parentheses -Wno-unused-but-set-variable)
endif()

install(TARGETS gt5p RUNTIME DESTINATION bin)
