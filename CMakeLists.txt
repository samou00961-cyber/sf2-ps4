cmake_minimum_required(VERSION 3.20)
project(sf2_ps4 C CXX ASM)

# Shared PS4 foundation (Clang 21, libc++ 21, Mesa 26.0.8 RADV, VideoOut WSI, packaging)
set(PS4_KIT_NETFS OFF CACHE BOOL "Disable SMB/NFS netfs (no libsmb2/libnfs needed)" FORCE)
include($ENV{HOME}/ps4-kit/ps4-kit.cmake)

# Fold sf2recomp's custom HLE registry sections (resets, hle_impls, services) into .data:
# PacBrew create-fself ignores orphan WA sections between .data and .bss when computing the RW
# PT_LOAD p_filesz/p_memsz, truncating the tail of .bss and causing OrbisOS rtld PRX_INVALID_IMAGE
# (reloc_non_plt failure) whenever an R_X86_64_RELATIVE relocation targets late .bss symbols.
if (DEFINED PS4_LINK_SCRIPT AND EXISTS "${PS4_LINK_SCRIPT}")
    file(READ "${PS4_LINK_SCRIPT}" _sf2_link_text)
    # PacBrew create-fself forces PT_TLS p_align=0x20; aligning only the END of .tls
    # leaves p_memsz % 0x20 == 0x10 whenever .tls starts at an odd 0x10 boundary,
    # shifting EVERY TLS variable by -16 B on OrbisOS (crash at guest_call dcache=NULL).
    # Align BOTH start and end of .tls to 0x40 so p_memsz is ALWAYS a multiple of 0x40.
    string(REPLACE ".tls : {" ".tls : ALIGN(0x40) {" _sf2_link_text "${_sf2_link_text}")
    string(REPLACE "*(.data .data.*)"
        "*(.data .data.*)\n\t\t. = ALIGN(8);\n\t\tPROVIDE(__start_resets = .);\n\t\tKEEP(*(resets))\n\t\tPROVIDE(__stop_resets = .);\n\t\t. = ALIGN(8);\n\t\tPROVIDE(__start_hle_impls = .);\n\t\tKEEP(*(hle_impls))\n\t\tPROVIDE(__stop_hle_impls = .);\n\t\t. = ALIGN(8);\n\t\tPROVIDE(__start_services = .);\n\t\tKEEP(*(services))\n\t\tPROVIDE(__stop_services = .);"
        _sf2_link_text "${_sf2_link_text}")
    file(WRITE "${PS4_LINK_SCRIPT}" "${_sf2_link_text}")
endif ()

set(SF2_SRC "$ENV{HOME}/sf2recomp-ps4" CACHE PATH "Path to bipinkrish/sf2recomp clone")
set(SF2_DEPS "$ENV{HOME}/sf2-ps4-deps" CACHE PATH "Path to glslang/VMA/stb deps")
set(SF2_GEN_DIR "${SF2_SRC}/game/gen" CACHE PATH "Path to generated Switch C code (main/, sdk/)")
option(SF2_NO_GAME_GEN "Build runtime + stub game tables (validation build without Switch dump)" ON)

set(SF2_PS4_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ps4")
set(GLSLANG_PREFIX "${SF2_DEPS}/glslang-ps4-prefix")

# ---- Runtime sources (exact mirror of sf2recomp Makefile minus host platform/*.c)
file(GLOB SF2_RT_TOP "${SF2_SRC}/runtime/*.c")
file(GLOB SF2_RT_HLE "${SF2_SRC}/runtime/hle/*.c")
file(GLOB SF2_RT_SVC "${SF2_SRC}/runtime/services/*.c")
file(GLOB SF2_RT_NVN "${SF2_SRC}/runtime/nvn/*.c")
file(GLOB SF2_RT_MAXWELL "${SF2_SRC}/runtime/nvn/maxwell/*.c")
file(GLOB SF2_RT_VK_C "${SF2_SRC}/runtime/nvn/vulkan/*.c")
file(GLOB SF2_RT_VK_CPP "${SF2_SRC}/runtime/nvn/vulkan/*.cpp")
file(GLOB SF2_RT_UI "${SF2_SRC}/runtime/ui/*.c")

# Exclude Android-only movie decoder (unused when !__ANDROID__)
list(FILTER SF2_RT_HLE EXCLUDE REGEX "movie_android\\.c$")

set(SF2_ALL_RT_C
    ${SF2_RT_TOP}
    ${SF2_RT_HLE}
    ${SF2_RT_SVC}
    ${SF2_RT_NVN}
    ${SF2_RT_MAXWELL}
    ${SF2_RT_VK_C}
    ${SF2_RT_UI}
    ${SF2_PS4_DIR}/sf2_platform_ps4.c
    ${SF2_PS4_DIR}/sf2_boot_splash.c
)

# ---- Optional generated game code (or stub for runtime-only validation)
if (SF2_NO_GAME_GEN)
    set(SF2_GEN_SRC ${SF2_PS4_DIR}/game_gen_stub.c)
else ()
    file(GLOB SF2_GEN_MAIN "${SF2_GEN_DIR}/main/*.c")
    file(GLOB SF2_GEN_SDK  "${SF2_GEN_DIR}/sdk/*.c")
    set(SF2_GEN_SRC ${SF2_GEN_MAIN} ${SF2_GEN_SDK})
    if (NOT SF2_GEN_SRC)
        message(FATAL_ERROR "SF2_NO_GAME_GEN=OFF but no generated C files found in ${SF2_GEN_DIR}")
    endif ()
endif ()

# ---- Shims library (Vulkan dispatch, shaderc->glslang, SDL3->Orbis)
add_library(sf2_ps4_shims STATIC
    ${SF2_PS4_DIR}/vk_ps4_dispatch.cpp
    ${SF2_PS4_DIR}/shaderc_glslang_shim.cpp
    ${SF2_PS4_DIR}/sdl3_ps4.cpp
)
target_compile_features(sf2_ps4_shims PRIVATE cxx_std_17)
target_compile_options(sf2_ps4_shims PRIVATE -O2 -march=btver2 -mcx16 -fno-math-errno -fno-trapping-math)
target_include_directories(sf2_ps4_shims PUBLIC
    ${SF2_PS4_DIR}/sdl3
    ${SF2_PS4_DIR}
    ${PS4_MESA_SRC}/include
    ${GLSLANG_PREFIX}/include
    ${SF2_DEPS}/vma/include
    ${SF2_DEPS}/stb
    ${PS4_KIT_DIR}/gpu
)

# ---- Main executable
add_executable(sf2_ps4
    ${SF2_ALL_RT_C}
    ${SF2_RT_VK_CPP}
    ${SF2_GEN_SRC}
)

set_source_files_properties(${SF2_ALL_RT_C} PROPERTIES
    COMPILE_OPTIONS "-O2;-march=btver2;-mcx16;-fno-math-errno;-fno-trapping-math;-fno-strict-aliasing;-Wall;-Wno-unused-function;-Wno-format;-Wno-unused-variable"
)
set_source_files_properties(${SF2_RT_VK_CPP} PROPERTIES
    COMPILE_OPTIONS "-O2;-march=btver2;-mcx16;-fno-math-errno;-fno-trapping-math;-std=c++17;-fno-strict-aliasing;-Wall;-Wno-unused-function;-Wno-format"
)
if (NOT SF2_NO_GAME_GEN)
    set_target_properties(sf2_ps4 PROPERTIES
        C_COMPILER_LAUNCHER "bash;${CMAKE_CURRENT_SOURCE_DIR}/tools/sf2_cc_opt.sh"
    )
    set_source_files_properties(${SF2_GEN_SRC} PROPERTIES
        COMPILE_OPTIONS "-O2;-march=btver2;-mcx16;-fno-math-errno;-fno-trapping-math;-fno-strict-aliasing;-Wno-return-type;-Wno-unused-label;-Wno-unused-command-line-argument;-fvisibility=hidden"
    )
    # Large native C++ Unity engine chunks that compile quickly at -O1 (~1-25s) but stall -O2.
    set(SF2_O1_NAMES
        main_047.c main_662.c main_704.c main_735.c main_739.c main_759.c
    )
    set(SF2_O1_FILES)
    foreach (_name IN LISTS SF2_O1_NAMES)
        if (EXISTS "${SF2_GEN_DIR}/main/${_name}")
            list(APPEND SF2_O1_FILES "${SF2_GEN_DIR}/main/${_name}")
        endif ()
    endforeach ()
    if (SF2_O1_FILES)
        set_source_files_properties(${SF2_O1_FILES} PROPERTIES
            COMPILE_OPTIONS "-O1;-march=btver2;-mcx16;-fno-math-errno;-fno-trapping-math;-fno-strict-aliasing;-Wno-return-type;-Wno-unused-label;-Wno-unused-command-line-argument;-fvisibility=hidden"
        )
    endif ()
    # Truly monolithic CFG chunks that stall Clang -O1: keep at -O0.
    set(SF2_SLOW_NAMES
        main_048.c main_183.c main_188.c main_526.c
        main_673.c main_715.c main_746.c main_770.c sdk_090.c
    )
    set(SF2_SLOW_FILES)
    foreach (_name IN LISTS SF2_SLOW_NAMES)
        if (EXISTS "${SF2_GEN_DIR}/main/${_name}")
            list(APPEND SF2_SLOW_FILES "${SF2_GEN_DIR}/main/${_name}")
        endif ()
        if (EXISTS "${SF2_GEN_DIR}/sdk/${_name}")
            list(APPEND SF2_SLOW_FILES "${SF2_GEN_DIR}/sdk/${_name}")
        endif ()
    endforeach ()
    if (SF2_SLOW_FILES)
        set_source_files_properties(${SF2_SLOW_FILES} PROPERTIES
            COMPILE_OPTIONS "-O0;-march=btver2;-mcx16;-fno-math-errno;-fno-trapping-math;-fno-strict-aliasing;-Wno-return-type;-Wno-unused-label;-Wno-unused-command-line-argument;-fvisibility=hidden"
        )
    endif ()
endif ()

target_compile_definitions(sf2_ps4 PRIVATE
    SF2_MOVIE_SDL_PROCESS=1
    SF2_PLATFORM_PS4=1
)

target_include_directories(sf2_ps4 PRIVATE
    ${SF2_SRC}/runtime
    ${SF2_SRC}/runtime/nvn
    ${SF2_SRC}/third_party/smaa
    ${SF2_SRC}/third_party/smaa/Textures
    ${SF2_PS4_DIR}/sdl3
    ${SF2_PS4_DIR}
    ${SF2_DEPS}/vma/include
    ${PS4_MESA_SRC}/include
    ${PS4_KIT_DIR}/runtime
    ${PS4_KIT_DIR}/gpu
)

target_link_libraries(sf2_ps4 PRIVATE
    sf2_ps4_shims
    ${GLSLANG_PREFIX}/lib/libglslang.a
    ${GLSLANG_PREFIX}/lib/libglslang-default-resource-limits.a
    ${GLSLANG_PREFIX}/lib/libSPVRemapper.a
    ScePad
    SceAudioOut
    SceUserService
    SceSysmodule
)

# Link Mesa 26.0.8 RADV + VideoOut WSI + ps4-kit runtime + generate eboot.bin
ps4_kit_link_mesa(sf2_ps4)

# Force static libc++ 21 / libc++abi 21 ahead of OpenOrbis's -lSceLibcInternal:
# otherwise operator new/delete (and C++ RTTI/exceptions) resolve to SceLibcInternal's
# ~12.7 MiB internal heap and glslang throws std::bad_alloc on the first shader.
target_link_libraries(sf2_ps4 PRIVATE
    ${PS4_SYSROOT}/lib/libc++.a
    ${PS4_SYSROOT}/lib/libc++abi.a
)

ps4_kit_app(sf2_ps4)
