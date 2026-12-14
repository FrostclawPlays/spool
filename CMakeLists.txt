cmake_minimum_required(VERSION 3.21)
project(Spool VERSION 1.1 LANGUAGES CXX)
if(WIN32)
    enable_language(RC)
    enable_language(C)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)

# Linux talks to the desktop over D-Bus (MPRIS, screen saver inhibition). Windows has
# its own APIs for both, so Qt's D-Bus module is only needed elsewhere.
set(SPOOL_QT_COMPONENTS Widgets OpenGLWidgets Network)
if(NOT WIN32)
    list(APPEND SPOOL_QT_COMPONENTS DBus)
endif()
find_package(Qt6 6.4 REQUIRED COMPONENTS ${SPOOL_QT_COMPONENTS})
find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil)

# MSYS2's pkgconf rewrites "/ucrt64/include" into the folder that the toolchain really
# lives in, but only for some .pc files (mpv.pc is one that it leaves alone). The
# native CMake cannot find a path in that form, and it refuses to generate the build.
# Map such a path onto the toolchain's folder, and drop one that is the toolchain's own
# include folder, which the compiler searches without being told.
if(WIN32)
    get_filename_component(_spool_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_spool_toolchain_root "${_spool_compiler_bin}/.." ABSOLUTE)
    foreach(_spool_target PkgConfig::MPV PkgConfig::FFMPEG)
        get_target_property(_spool_dirs ${_spool_target} INTERFACE_INCLUDE_DIRECTORIES)
        if(NOT _spool_dirs)
            continue()
        endif()
        set(_spool_kept "")
        foreach(_spool_dir IN LISTS _spool_dirs)
            set(_spool_native "${_spool_dir}")
            if(NOT EXISTS "${_spool_native}"
                    AND _spool_dir MATCHES "^/(ucrt64|mingw64|clang64|clangarm64)(/.*)?$")
                set(_spool_native "${_spool_toolchain_root}${CMAKE_MATCH_2}")
            endif()
            get_filename_component(_spool_native "${_spool_native}" ABSOLUTE)
            if(_spool_native STREQUAL "${_spool_toolchain_root}/include")
                continue()
            endif()
            if(EXISTS "${_spool_native}")
                list(APPEND _spool_kept "${_spool_native}")
            else()
                message(STATUS "Spool: ignoring the include folder ${_spool_dir} of ${_spool_target}: it does not exist")
            endif()
        endforeach()
        if(_spool_kept)
            set_property(TARGET ${_spool_target} PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${_spool_kept}")
        else()
            set_property(TARGET ${_spool_target} PROPERTY INTERFACE_INCLUDE_DIRECTORIES)
        endif()
    endforeach()
endif()

# libva is optional. With it, the hardware check lists the decode profiles of
# each GPU's VA-API driver (AMD UVD and VCN, Intel Quick Sync). Windows has no
# VA-API: the hardware check asks Direct3D 11 instead.
if(NOT WIN32)
    pkg_check_modules(LIBVA IMPORTED_TARGET libva libva-drm)
endif()

# Wayland support is optional: idle inhibition through the compositor's own protocol,
# for compositors with no D-Bus screen saver service, and activating the window with
# a launcher's token. It needs Qt 6.5 or newer with its private headers (Fedora:
# qt6-qtbase-private-devel), libwayland-client, wayland-scanner, and the protocol
# files of wayland-protocols. Without any of these Spool builds without it.
option(SPOOL_WAYLAND "Build Wayland idle inhibition and window activation when the build requirements are found" ON)
set(SPOOL_WAYLAND_ENABLED OFF)
if(SPOOL_WAYLAND AND NOT WIN32)
    set(_wayland_missing "")
    if(Qt6_VERSION VERSION_LESS 6.5)
        list(APPEND _wayland_missing "Qt 6.5 or newer (found ${Qt6_VERSION})")
    endif()
    # Qt warns about any use of its private headers. This use is deliberate.
    set(QT_NO_PRIVATE_MODULE_WARNING ON)
    find_package(Qt6 QUIET OPTIONAL_COMPONENTS GuiPrivate)
    if(NOT TARGET Qt6::GuiPrivate)
        list(APPEND _wayland_missing "Qt's private headers (Fedora: qt6-qtbase-private-devel)")
    endif()
    pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    if(NOT WAYLAND_CLIENT_FOUND)
        list(APPEND _wayland_missing "wayland-client (Fedora: wayland-devel)")
    endif()
    pkg_get_variable(WAYLAND_SCANNER wayland-scanner wayland_scanner)
    if(NOT WAYLAND_SCANNER)
        list(APPEND _wayland_missing "wayland-scanner (Fedora: wayland-devel)")
    endif()
    pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
    set(SPOOL_IDLE_INHIBIT_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml")
    set(SPOOL_XDG_ACTIVATION_XML "${WAYLAND_PROTOCOLS_DIR}/staging/xdg-activation/xdg-activation-v1.xml")
    if(NOT WAYLAND_PROTOCOLS_DIR OR NOT EXISTS "${SPOOL_IDLE_INHIBIT_XML}" OR NOT EXISTS "${SPOOL_XDG_ACTIVATION_XML}")
        list(APPEND _wayland_missing "the wayland-protocols files (Fedora: wayland-protocols-devel)")
    endif()

    if(NOT _wayland_missing)
        # Qt builds the Wayland window interface only when it has Wayland support itself.
        include(CheckCXXSourceCompiles)
        set(CMAKE_REQUIRED_LIBRARIES Qt6::Gui Qt6::GuiPrivate)
        check_cxx_source_compiles("
            #include <QGuiApplication>
            #include <QWindow>
            #include <QtGui/qpa/qplatformwindow_p.h>
            int main() {
                auto *application = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
                QWindow *window = nullptr;
                auto *native = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
                return application && native && native->surface() && application->display();
            }" SPOOL_QT_HAS_WAYLAND_INTERFACE)
        unset(CMAKE_REQUIRED_LIBRARIES)
        if(NOT SPOOL_QT_HAS_WAYLAND_INTERFACE)
            list(APPEND _wayland_missing "a Qt built with Wayland support")
        endif()
    endif()

    if(_wayland_missing)
        list(JOIN _wayland_missing ", " _wayland_missing_text)
        message(WARNING "Building without Wayland idle inhibition and window activation. Missing: ${_wayland_missing_text}.")
    else()
        set(SPOOL_WAYLAND_ENABLED ON)
        enable_language(C)
    endif()
endif()

add_executable(spool
    src/main.cpp
    src/HwReport.cpp
    src/HwReport.h
    src/MainWindow.cpp
    src/MainWindow.h
    src/IdleInhibitor.h
    src/SingleInstance.cpp
    src/SingleInstance.h
    src/WaylandBridge.cpp
    src/WaylandBridge.h
    src/PlaylistFile.cpp
    src/PlaylistFile.h
    src/PlaylistMoves.h
    src/PlaylistView.cpp
    src/PlaylistView.h
    src/ResumeStore.cpp
    src/ResumeStore.h
    src/MpvWidget.cpp
    src/MpvWidget.h
    src/SeekSlider.h
    src/EqualizerDialog.cpp
    src/EqualizerDialog.h
    src/VideoSettings.cpp
    src/VideoSettings.h
    src/VideoSettingsDialog.cpp
    src/VideoSettingsDialog.h
    src/FFmpegInfo.cpp
    src/FFmpegInfo.h
    src/HwProbe.h
    src/HwProbeShared.cpp
    src/HwProbeShared.h
    src/CodecDialog.cpp
    src/CodecDialog.h
    data/spool.qrc
)

if(WIN32)
    target_sources(spool PRIVATE
        src/IdleInhibitorWin.cpp
        src/HwProbeWin.cpp
        src/MediaKeys.cpp
        src/MediaKeys.h
    )
    # The program icon and the version shown in the file's properties.
    set(SPOOL_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/spool.ico")
    set(SPOOL_MANIFEST_FILE "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/spool.manifest")
    set(SPOOL_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
    set(SPOOL_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
    if(PROJECT_VERSION_PATCH)
        set(SPOOL_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
    else()
        set(SPOOL_VERSION_PATCH 0)
    endif()
    configure_file(packaging/windows/spool.rc.in "${CMAKE_CURRENT_BINARY_DIR}/spool.rc" @ONLY)
    target_sources(spool PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/spool.rc")
    # A window program, so double-clicking it opens no console.
    set_target_properties(spool PROPERTIES WIN32_EXECUTABLE ON)

    # spool.com starts spool.exe in the console that ran it and waits, which a shell
    # does not do for a window program. See the file for the details.
    add_executable(spool_console packaging/windows/console.c)
    set_target_properties(spool_console PROPERTIES OUTPUT_NAME spool SUFFIX ".com")
else()
    target_sources(spool PRIVATE
        src/CoverArt.cpp
        src/CoverArt.h
        src/HwProbe.cpp
        src/IdleInhibitor.cpp
        src/MprisService.cpp
        src/MprisService.h
    )
endif()

target_compile_definitions(spool PRIVATE SPOOL_VERSION="${PROJECT_VERSION}")
target_compile_options(spool PRIVATE -Wall -Wextra)
target_link_libraries(spool PRIVATE
    Qt6::Widgets
    Qt6::OpenGLWidgets
    Qt6::Network
    PkgConfig::MPV
    PkgConfig::FFMPEG
)
if(WIN32)
    # d3d11, dxgi, and dxguid for the hardware check, shell32 and user32 for the
    # taskbar identity, the media keys, and the console of --version and --hw-report.
    target_link_libraries(spool PRIVATE d3d11 dxgi dxguid shell32 user32)
else()
    target_link_libraries(spool PRIVATE Qt6::DBus)
endif()

if(SPOOL_WAYLAND_ENABLED)
    # The two protocols come from wayland-protocols as XML. wayland-scanner turns
    # them into the C code that marshals their requests.
    foreach(_protocol IN ITEMS
            "idle-inhibit-unstable-v1|${SPOOL_IDLE_INHIBIT_XML}"
            "xdg-activation-v1|${SPOOL_XDG_ACTIVATION_XML}")
        string(REPLACE "|" ";" _protocol "${_protocol}")
        list(GET _protocol 0 _name)
        list(GET _protocol 1 _xml)
        set(_code "${CMAKE_CURRENT_BINARY_DIR}/${_name}-protocol.c")
        set(_header "${CMAKE_CURRENT_BINARY_DIR}/${_name}-client-protocol.h")
        add_custom_command(OUTPUT "${_code}"
            COMMAND "${WAYLAND_SCANNER}" private-code "${_xml}" "${_code}"
            DEPENDS "${_xml}" VERBATIM)
        add_custom_command(OUTPUT "${_header}"
            COMMAND "${WAYLAND_SCANNER}" client-header "${_xml}" "${_header}"
            DEPENDS "${_xml}" VERBATIM)
        target_sources(spool PRIVATE "${_code}" "${_header}")
        # Generated code, not ours to hold to this project's warning level.
        set_source_files_properties("${_code}" PROPERTIES COMPILE_OPTIONS "-w")
    endforeach()
    target_include_directories(spool PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(spool PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND_CLIENT)
    target_compile_definitions(spool PRIVATE SPOOL_HAS_WAYLAND=1)
endif()

if(NOT WIN32)
    if(LIBVA_FOUND)
        target_link_libraries(spool PRIVATE PkgConfig::LIBVA)
        target_compile_definitions(spool PRIVATE SPOOL_HAVE_LIBVA=1)
    else()
        message(WARNING "libva not found: the hardware check cannot list VA-API decode profiles")
    endif()
endif()

if(WIN32)
    # One flat folder: packaging/windows/build-windows.sh adds the Qt, libmpv, and FFmpeg
    # libraries beside the program, and the installer and the zip both pack that folder.
    install(TARGETS spool spool_console RUNTIME DESTINATION .)
    install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
    install(FILES packaging/windows/NOTICE.txt DESTINATION .)
else()
    install(TARGETS spool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES data/spool.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES data/icons/hicolor/scalable/apps/spool.svg
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES data/icons/hicolor/256x256/apps/spool.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
endif()
