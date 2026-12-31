# SDL3 support based on ioq3 integration by Tim Angus
# https://github.com/ioquake/ioq3/tree/sdl3
# with some additional AI assisted modifications

if(NOT BUILD_CLIENT)
    return()
endif()

list(APPEND CLIENT_DEFINITIONS CMOD_SDL3)
list(APPEND RENDERER_DEFINITIONS CMOD_SDL3)

if(EMSCRIPTEN)
    # Emscripten provides its own self contained SDL setup
    list(APPEND CLIENT_COMPILE_OPTIONS -sUSE_SDL=3)
    list(APPEND CLIENT_LINK_OPTIONS -sUSE_SDL=3)
    return()
endif()

# Handle USE_INTERNAL_SDL3 and CMOD_SDL3_LINKAGE options
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(sdl3_default_internal ${USE_INTERNAL_LIBS})
    set(sdl3_default_linkage STATIC)
else()
    set(sdl3_default_internal OFF)
    set(sdl3_default_linkage SHARED)
endif()
option(USE_INTERNAL_SDL3 "Build SDL3 from the bundled submodule" ${sdl3_default_internal})
set(CMOD_SDL3_LINKAGE "${sdl3_default_linkage}" CACHE STRING "SDL3 client linkage (STATIC or SHARED)")
set_property(CACHE CMOD_SDL3_LINKAGE PROPERTY STRINGS STATIC SHARED)

if(CMOD_SDL3_LINKAGE STREQUAL "STATIC")
    set(sdl3_component SDL3-static)
elseif(CMOD_SDL3_LINKAGE STREQUAL "SHARED")
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        message(FATAL_ERROR "macOS requires -DCMOD_SDL3_LINKAGE=STATIC")
    endif()
    set(sdl3_component SDL3-shared)
else()
    message(FATAL_ERROR "CMOD_SDL3_LINKAGE must be STATIC or SHARED (got '${CMOD_SDL3_LINKAGE}')")
endif()

if(WIN32 AND CMOD_SDL3_LINKAGE STREQUAL "STATIC")
    # SDL's Windows archive can contain C++ objects. Enable its link language for the client.
    enable_language(CXX)
endif()

if(USE_INTERNAL_SDL3)
    message(STATUS "SDL3 provider: submodule (${sdl3_component})")
    set(sdl3_source_dir "${SOURCE_DIR}/cmod/sdl/sdl3")
    if(NOT EXISTS "${sdl3_source_dir}/CMakeLists.txt")
        message(FATAL_ERROR "SDL3 sources missing. Run git submodule update --init -- code/cmod/sdl/sdl3")
    endif()
    block(SCOPE_FOR VARIABLES)
        set(SDL_STATIC OFF)
        set(SDL_SHARED OFF)
        set(SDL_${CMOD_SDL3_LINKAGE} ON)
        set(SDL_INSTALL OFF)
        set(SDL_TEST_LIBRARY OFF)
        set(SDL_TESTS OFF)
        set(SDL_EXAMPLES OFF)
        add_subdirectory("${sdl3_source_dir}" "${CMAKE_BINARY_DIR}/_deps/sdl3-build" EXCLUDE_FROM_ALL)
    endblock()

    if(UNIX AND TARGET SDL3-shared)
        # The engine's empty shared library prefix is for loadable game and renderer modules.
        set_property(TARGET SDL3-shared PROPERTY PREFIX "lib")
        if(CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
            # The OpenBSD port of SDL 3.4 uses libSDL3.so.0.1.
            set_target_properties(SDL3-shared PROPERTIES VERSION 0.1 SOVERSION 0.1)
        endif()
    endif()
else()
    message(STATUS "SDL3 provider: installed package (${sdl3_component})")
    find_package(SDL3 3.2.0 CONFIG REQUIRED COMPONENTS ${sdl3_component})
endif()

if(NOT TARGET SDL3::${sdl3_component})
    message(FATAL_ERROR "The selected SDL3 provider does not supply SDL3::${sdl3_component}")
endif()

if(UNIX AND CMOD_SDL3_LINKAGE STREQUAL "SHARED")
    # CI distributes the build-tree client as well as the installed one.
    function(cmod_sdl3_set_client_rpath)
        set_property(TARGET ${CLIENT_BINARY} PROPERTY BUILD_WITH_INSTALL_RPATH TRUE)
    endfunction()
    list(APPEND POST_CONFIGURE_FUNCTIONS cmod_sdl3_set_client_rpath)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND CPACK_DEBIAN_PACKAGE_DEPENDS "libsdl3-0 (>= 3.2.0)")
        list(JOIN CPACK_DEBIAN_PACKAGE_DEPENDS ", " CPACK_DEBIAN_PACKAGE_DEPENDS)
    endif()
endif()

list(APPEND CLIENT_LIBRARIES SDL3::${sdl3_component})
if(USE_RENDERER_DLOPEN)
    list(APPEND RENDERER_LIBRARIES SDL3::Headers)
    list(APPEND CLIENT_DEFINITIONS CMOD_SDL_RENDERER_INTERFACE)
    list(APPEND RENDERER_DEFINITIONS CMOD_SDL_RENDERER_INTERFACE)
    list(APPEND CLIENT_BINARY_SOURCES ${SOURCE_DIR}/cmod/sdl/sdl3_renderer_export.c)
endif()
