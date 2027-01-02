message(STATUS "in eliteforce")

option(ELITEFORCE_OLD_WINDOWS_BINARY_NAMES "Use old binary names on Windows to avoid breaking links" ON)
option(ELITEFORCE_SECURITY_HARDENING "Use extra security hardening compiler options" ON)
option(USE_SDL3 "Use SDL3 instead of SDL2" ON)

if(EMSCRIPTEN)
    # Emscripten doesn't like dashes in names
    set(SERVER_NAME cMod_dedicated)
    set(CLIENT_NAME cMod)
elseif(ELITEFORCE_OLD_WINDOWS_BINARY_NAMES AND WIN32)
    include(utils/arch)
    if(ARCH STREQUAL "x86")
        set(SERVER_NAME cmod_dedicated.x86)
        set(CLIENT_NAME ioEF-cMod.x86)
    elseif(ARCH STREQUAL "x86_64")
        set(SERVER_NAME cmod_dedicated.x86_64)
        set(CLIENT_NAME ioEF-cMod.x86_64)
    endif()
else()
    set(SERVER_NAME cMod-dedicated)
    set(CLIENT_NAME cMod-stvoyHM)
endif()

set(ELITEFORCE_RENDERER_PREFIX cmod_renderer_)
add_compile_definitions(RENDERER_PREFIX="${ELITEFORCE_RENDERER_PREFIX}")

find_package(Threads REQUIRED)
list(APPEND CLIENT_LIBRARIES Threads::Threads)

set(ELITEFORCE_COMMON_SOURCES
    ${SOURCE_DIR}/cmod/cmod_asset_checks.c
    ${SOURCE_DIR}/cmod/cmod_cmd.c
    ${SOURCE_DIR}/cmod/cmod_cvar.c
    ${SOURCE_DIR}/cmod/cmod_logging.c
    ${SOURCE_DIR}/cmod/cmod_mem.c
    ${SOURCE_DIR}/cmod/cmod_misc.c
    ${SOURCE_DIR}/cmod/vm_extensions.c
    ${SOURCE_DIR}/cmod/server/sv_cmd_tools.c
    ${SOURCE_DIR}/cmod/server/sv_maptable.c
    ${SOURCE_DIR}/cmod/server/sv_misc.c
    ${SOURCE_DIR}/cmod/server/sv_record_common.c
    ${SOURCE_DIR}/cmod/server/sv_record_convert.c
    ${SOURCE_DIR}/cmod/server/sv_record_main.c
    ${SOURCE_DIR}/cmod/server/sv_record_spectator.c
    ${SOURCE_DIR}/cmod/server/sv_record_writer.c
)

set(ELITEFORCE_MAD_SOURCES
    ${SOURCE_DIR}/cmod/mad/mad_bit.c
    ${SOURCE_DIR}/cmod/mad/mad_decoder.c
    ${SOURCE_DIR}/cmod/mad/mad_fixed.c
    ${SOURCE_DIR}/cmod/mad/mad_frame.c
    ${SOURCE_DIR}/cmod/mad/mad_layer12.c
    ${SOURCE_DIR}/cmod/mad/mad_layer3.c
    ${SOURCE_DIR}/cmod/mad/mad_madhuffman.c
    ${SOURCE_DIR}/cmod/mad/mad_stream.c
    ${SOURCE_DIR}/cmod/mad/mad_synth.c
    ${SOURCE_DIR}/cmod/mad/mad_timer.c
    ${SOURCE_DIR}/cmod/mad/mad_version.c
)

include(utils/disable_warnings)
disable_warnings(${ELITEFORCE_MAD_SOURCES})

set(ELITEFORCE_CLIENT_SOURCES
    ${SOURCE_DIR}/cmod/aspect_correct.c
    ${SOURCE_DIR}/cmod/cmod_crosshair.c
    ${SOURCE_DIR}/cmod/cmod_crosshair_builtins.c
    ${SOURCE_DIR}/cmod/cmod_map_adjust.c
    ${SOURCE_DIR}/cmod/snd_codec_mp3.c
    ${SOURCE_DIR}/cmod/window_handling.c
    ${ELITEFORCE_MAD_SOURCES}
)

list(APPEND CLIENT_BINARY_SOURCES ${ELITEFORCE_COMMON_SOURCES} ${ELITEFORCE_CLIENT_SOURCES})
list(APPEND SERVER_BINARY_SOURCES ${ELITEFORCE_COMMON_SOURCES})
list(APPEND RENDERER_GL1_BINARY_SOURCES "${SOURCE_DIR}/cmod/cmod_fbo.c")
list(APPEND RENDERER_GL1_BINARY_SOURCES "${SOURCE_DIR}/cmod/cmod_renderer_misc.c")
list(APPEND RENDERER_GL2_BINARY_SOURCES "${SOURCE_DIR}/cmod/cmod_renderer_misc.c")
list(APPEND RENDERER_GL2_BINARY_SOURCES "${SOURCE_DIR}/cmod/gl2_gamma.c")

function(set_forced_include_global HEADER_PATH)
    # Convert relative path to absolute path if needed
    if(NOT IS_ABSOLUTE "${HEADER_PATH}")
        set(HEADER_PATH "${CMAKE_CURRENT_SOURCE_DIR}/${HEADER_PATH}")
    endif()

    message(STATUS "Adding forced include for targets in ${CMAKE_CURRENT_SOURCE_DIR}: ${HEADER_PATH}")

    if(MSVC)
        set(include_option "$<$<COMPILE_LANGUAGE:C,CXX>:/FI${HEADER_PATH}>")
    else()
        if(NOT CMAKE_C_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
            message(WARNING "Forced include may not be supported for compiler: ${CMAKE_C_COMPILER_ID}")
        endif()
        set(include_option "SHELL:-include \"${HEADER_PATH}\"")
    endif()

    # cMod declares its targets in this directory. Subprojects such as SDL declare their own.
    set(local_target "$<STREQUAL:$<TARGET_PROPERTY:SOURCE_DIR>,${CMAKE_CURRENT_SOURCE_DIR}>")
    add_compile_options("$<${local_target}:${include_option}>")
endfunction()

set_forced_include_global(${SOURCE_DIR}/cmod/cmod_defs.h)

if(MSVC)
    include(utils/arch)

    # Don't require msvcrt dll to be installed on client
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    # Fix possible crashes due to ERR_DROP during vm trap calls
    if(ARCH STREQUAL "x86_64" AND MSVC_VERSION GREATER_EQUAL 1910)
        set(CMOD_SETJMP_MSVC_X64_ASM ${SOURCE_DIR}/cmod/setjmp_msvc_x64.asm)
        list(APPEND CLIENT_BINARY_SOURCES ${CMOD_SETJMP_MSVC_X64_ASM})
        list(APPEND SERVER_BINARY_SOURCES ${CMOD_SETJMP_MSVC_X64_ASM})
        list(APPEND CLIENT_DEFINITIONS CMOD_MSVC_X64_SETJMP)
        list(APPEND SERVER_DEFINITIONS CMOD_MSVC_X64_SETJMP)
    endif()
endif()

if(ELITEFORCE_SECURITY_HARDENING)
    if(MSVC)
        add_compile_options("$<$<COMPILE_LANGUAGE:C>:/GS>")
        add_link_options(/DYNAMICBASE /NXCOMPAT)

        if(MSVC_VERSION GREATER_EQUAL 1900)
            add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/guard:cf>")
            add_link_options(/GUARD:CF)
        endif()

        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            add_link_options(/HIGHENTROPYVA)

            if(MSVC_VERSION GREATER_EQUAL 1927)
                add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/guard:ehcont>")
                add_link_options(/guard:ehcont)
                add_link_options(/CETCOMPAT)
            endif()
        endif()
    elseif(NOT EMSCRIPTEN AND CMAKE_C_COMPILER_ID MATCHES "^(GNU|AppleClang|Clang)$")
        add_compile_options("$<$<COMPILE_LANGUAGE:C>:-fstack-protector-strong>")

        if(WIN32)
            add_link_options(LINKER:--dynamicbase LINKER:--nxcompat)

            if(CMAKE_SIZEOF_VOID_P EQUAL 8)
                add_link_options(LINKER:--high-entropy-va)
            endif()
        elseif(UNIX AND NOT APPLE)
            add_compile_definitions("$<$<AND:$<COMPILE_LANGUAGE:C>,$<NOT:$<CONFIG:Debug>>>:_FORTIFY_SOURCE=2>")
            add_link_options(LINKER:-z,relro LINKER:-z,now LINKER:-z,noexecstack)
        endif()
    endif()
endif()

# Set RENDERER_GL1 and RENDERER_GL2 defines so shared code can identify
# which renderer it is being built into
function(eliteforce_set_renderer_definitions)
    if(BUILD_CLIENT)
        foreach(RENDERER IN ITEMS GL1 GL2)
            if(BUILD_RENDERER_${RENDERER})
                if(USE_RENDERER_DLOPEN)
                    target_compile_definitions(
                        ${RENDERER_${RENDERER}_BINARY}
                        PRIVATE RENDERER_${RENDERER})
                else()
                    set_property(
                        SOURCE ${RENDERER_${RENDERER}_BINARY_SOURCES}
                        APPEND PROPERTY COMPILE_DEFINITIONS
                        RENDERER_${RENDERER})
                endif()
            endif()
        endforeach()
    endif()
endfunction()
cmake_language(DEFER CALL eliteforce_set_renderer_definitions)
