cmake_minimum_required(VERSION 3.21)
project(Spool VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)

find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets OpenGLWidgets DBus Network)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil)
# libva is optional. With it, the hardware check lists the decode profiles of
# each GPU's VA-API driver (AMD UVD and VCN, Intel Quick Sync).
pkg_check_modules(LIBVA IMPORTED_TARGET libva libva-drm)

# Wayland support is optional: idle inhibition through the compositor's own protocol,
# for compositors with no D-Bus screen saver service, and activating the window with
# a launcher's token. It needs Qt 6.5 or newer with its private headers (Fedora:
# qt6-qtbase-private-devel), libwayland-client, wayland-scanner, and the protocol
# files of wayland-protocols. Without any of these Spool builds without it.
option(SPOOL_WAYLAND "Build Wayland idle inhibition and window activation when the build requirements are found" ON)
set(SPOOL_WAYLAND_ENABLED OFF)
if(SPOOL_WAYLAND)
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
    src/CoverArt.cpp
    src/CoverArt.h
    src/HwReport.cpp
    src/HwReport.h
    src/MainWindow.cpp
    src/MainWindow.h
    src/IdleInhibitor.cpp
    src/IdleInhibitor.h
    src/MprisService.cpp
    src/MprisService.h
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
    src/HwProbe.cpp
    src/HwProbe.h
    src/CodecDialog.cpp
    src/CodecDialog.h
    data/spool.qrc
)

target_compile_definitions(spool PRIVATE SPOOL_VERSION="${PROJECT_VERSION}")
target_compile_options(spool PRIVATE -Wall -Wextra)
target_link_libraries(spool PRIVATE
    Qt6::Widgets
    Qt6::OpenGLWidgets
    Qt6::DBus
    Qt6::Network
    PkgConfig::MPV
    PkgConfig::FFMPEG
)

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

if(LIBVA_FOUND)
    target_link_libraries(spool PRIVATE PkgConfig::LIBVA)
    target_compile_definitions(spool PRIVATE SPOOL_HAVE_LIBVA=1)
else()
    message(WARNING "libva not found: the hardware check cannot list VA-API decode profiles")
endif()

install(TARGETS spool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/spool.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/hicolor/scalable/apps/spool.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/icons/hicolor/256x256/apps/spool.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
