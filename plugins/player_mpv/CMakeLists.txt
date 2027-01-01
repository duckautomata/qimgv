# ============================================================================
#  player_mpv — video playback plugin backed by libmpv.
#
#  Loaded at runtime by qimgv (see gui/viewers/videoplayerinitproxy.cpp), so
#  it is a MODULE, not a shared library.
# ============================================================================

# --- Find libmpv ------------------------------------------------------------
# pkg-config works on every platform we support, including MSYS2/MinGW on
# Windows. QIMGV_MPV_DIR is an escape hatch for a hand-placed libmpv SDK
# (e.g. the prebuilt Windows package from mpv.io).
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(Mpv IMPORTED_TARGET mpv>=2.0)
    # mpv drags in every Requires.private .pc, and some MSYS2 packages hardcode
    # MSYS-style paths a native CMake cannot resolve. See cmake/PkgConfigFixup.cmake.
    qimgv_fix_pkgconfig_paths(PkgConfig::Mpv)
endif()

if(NOT Mpv_FOUND)
    set(QIMGV_MPV_DIR "" CACHE PATH "Path to a libmpv SDK (containing include/ and lib/)")
    if(NOT QIMGV_MPV_DIR AND DEFINED MPV_DIR)
        set(QIMGV_MPV_DIR "${MPV_DIR}")  # legacy name
    endif()
    # pkg-config also refuses mpv if the version of something it was built with does
    # not suit, although linking to it takes nothing of that. MSYS2 has had such a
    # case since December 2026: mpv asks for Lua 5.1, and LuaJIT, which took its
    # place there, calls itself 2.1. So look for libmpv itself, with a client API of
    # 2.0 or newer.
    if(NOT QIMGV_MPV_DIR)
        find_path(QIMGV_MPV_INCLUDE_DIR mpv/client.h)
        find_library(QIMGV_MPV_LIBRARY mpv)
        mark_as_advanced(QIMGV_MPV_INCLUDE_DIR QIMGV_MPV_LIBRARY)
        if(QIMGV_MPV_INCLUDE_DIR AND QIMGV_MPV_LIBRARY)
            file(STRINGS "${QIMGV_MPV_INCLUDE_DIR}/mpv/client.h" _mpv_api
                REGEX "define MPV_CLIENT_API_VERSION MPV_MAKE_VERSION\\([2-9],")
            if(_mpv_api)
                cmake_path(GET QIMGV_MPV_INCLUDE_DIR PARENT_PATH QIMGV_MPV_DIR)
            endif()
        endif()
    endif()
    if(NOT QIMGV_MPV_DIR)
        message(FATAL_ERROR
            "libmpv not found.\n"
            "  Linux:   install libmpv-dev / mpv-devel\n"
            "  MSYS2:   pacman -S mingw-w64-ucrt-x86_64-mpv\n"
            "  macOS:   brew install mpv\n"
            "Or point -DQIMGV_MPV_DIR=<path> at a libmpv SDK, "
            "or disable video with -DQIMGV_VIDEO_SUPPORT=OFF.")
    endif()
    message(STATUS "Using libmpv from ${QIMGV_MPV_DIR}")
endif()

# --- Target -----------------------------------------------------------------
# VideoPlayer and AudioPlayer are the plugin ABI: qimgv calls through their
# vtables across the DLL boundary, so the two sides have to agree on them exactly. It used to be a
# byte-for-byte copy in src/, which silently becomes a memory-corruption bug the
# moment one side gains a virtual the other lacks. Compile the app's copy
# instead -- the plugin still gets its own object code, just not its own source.
qt_add_library(player_mpv MODULE
    "${CMAKE_SOURCE_DIR}/qimgv/gui/viewers/videoplayer.cpp"
    "${CMAKE_SOURCE_DIR}/qimgv/gui/viewers/audioplayer.cpp"
    src/mpvwidget.cpp
    src/videoplayermpv.cpp
    src/audioplayermpv.cpp
)

# src first: plugin-local headers win over anything in the app directory.
target_include_directories(player_mpv PRIVATE src "${CMAKE_SOURCE_DIR}/qimgv/gui/viewers")

target_link_libraries(player_mpv PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGLWidgets
    qimgv::warnings
)

if(Mpv_FOUND)
    target_link_libraries(player_mpv PRIVATE PkgConfig::Mpv)
else()
    target_include_directories(player_mpv PRIVATE "${QIMGV_MPV_DIR}/include")
    target_link_directories(player_mpv PRIVATE
        "${QIMGV_MPV_DIR}/lib"
        "${QIMGV_MPV_DIR}/lib/$<IF:$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,x86_64,i686>")
    target_link_libraries(player_mpv PRIVATE mpv)
endif()

# Only CreatePlayerWidget() and CreateAudioPlayer() are part of the plugin ABI.
target_compile_definitions(player_mpv PRIVATE QIMGV_PLAYER_MPV_LIBRARY)

set_target_properties(player_mpv PROPERTIES
    PREFIX ""
    # qimgv looks for the plugin in a "plugins" dir next to the exe on Windows.
    LIBRARY_OUTPUT_DIRECTORY
        "$<IF:$<BOOL:${WIN32}>,${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/plugins,${CMAKE_RUNTIME_OUTPUT_DIRECTORY}>"
)

# --- Install ----------------------------------------------------------------
include(GNUInstallDirs)
if(WIN32)
    install(TARGETS player_mpv LIBRARY DESTINATION "${CMAKE_INSTALL_BINDIR}/plugins")
elseif(NOT APPLE)
    install(TARGETS player_mpv LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/qimgv")
endif()
