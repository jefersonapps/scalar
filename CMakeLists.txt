cmake_minimum_required(VERSION 3.21)
project(Scalar VERSION 1.6.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(CTest)
add_library(scalar_core src/documents/Document.cpp src/commands/History.cpp src/rendering/StrokeMesh.cpp src/persistence/ZipArchive.cpp src/geometry/Geometry.cpp src/recognition/ShapeRecognizer.cpp src/rendering/ShapeMesh.cpp src/tools/StrokeEraser.cpp src/rendering/BackgroundMesh.cpp)
target_include_directories(scalar_core PUBLIC src)
target_sources(scalar_core PRIVATE src/tools/GeometryTools.cpp src/tools/MagneticGeometry.cpp)
if(BUILD_TESTING)
    add_executable(geometry_tools_tests tests/geometry_tools_tests.cpp)
    target_link_libraries(geometry_tools_tests PRIVATE scalar_core)
    add_test(NAME geometry_tools COMMAND geometry_tools_tests)
    add_executable(core_tests tests/core_tests.cpp)
    target_link_libraries(core_tests PRIVATE scalar_core)
    add_test(NAME core COMMAND core_tests)
    add_executable(recognition_tests tests/recognition_tests.cpp)
    target_link_libraries(recognition_tests PRIVATE scalar_core)
    add_test(NAME recognition COMMAND recognition_tests)
    add_executable(eraser_tests tests/eraser_tests.cpp)
    target_link_libraries(eraser_tests PRIVATE scalar_core)
    add_test(NAME eraser COMMAND eraser_tests)
endif()
option(SCALAR_BUILD_DESKTOP "Build the Qt desktop application" ON)
if(SCALAR_BUILD_DESKTOP)
    if(WIN32)
        set(_scalar_min_qt_version 6.5)
    else()
        set(_scalar_min_qt_version 6.4)
    endif()
    find_package(Qt6 ${_scalar_min_qt_version} REQUIRED COMPONENTS LinguistTools Core Gui Quick QuickControls2 Sql Concurrent Pdf Svg Network)
    qt_standard_project_setup()
    add_library(scalar_desktop STATIC src/app/AppController.cpp src/app/AppController.h
        src/canvas/CanvasItem.cpp src/canvas/CanvasItem.h src/canvas/CanvasSelection.cpp src/rendering/CanvasScene.cpp src/input/InputManager.cpp src/input/InputManager.h
        src/persistence/ProjectStore.cpp src/persistence/ProjectStore.h
        src/persistence/Library.cpp src/persistence/Library.h src/persistence/Thumbnail.cpp src/persistence/TrashStore.cpp src/clipboard/ImageImporter.cpp src/documents/Backgrounds.cpp src/math/MathRenderer.cpp src/math/SvgValidation.cpp src/rendering/TextRenderer.cpp src/rendering/MathMesh.cpp src/pdf/PdfService.cpp src/pdf/PdfRenderCache.cpp src/app/AppPages.cpp)
    target_sources(scalar_desktop PRIVATE src/app/CommandShortcuts.cpp src/app/CommandShortcuts.h)
    target_sources(scalar_desktop PRIVATE src/app/NativeWindowFrame.cpp src/app/NativeWindowFrame.h)
    target_sources(scalar_desktop PRIVATE src/browser/BrowserResizePreview.cpp)
    target_sources(scalar_desktop PRIVATE src/clipboard/SelectionClipboard.cpp)
    target_sources(scalar_desktop PRIVATE src/input/CanvasCursor.cpp)
    target_sources(scalar_desktop PRIVATE src/app/AppBackup.cpp src/app/Language.cpp src/app/AppUpdates.cpp src/app/AppUpdates.h)
    qt_add_lrelease(scalar_desktop TS_FILES translations/scalar_en.ts QM_FILES_OUTPUT_VARIABLE scalar_qm)
    qt_add_resources(scalar_desktop languages PREFIX "/translations" BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${scalar_qm})
    target_sources(scalar_desktop PRIVATE src/input/NumericFieldCursor.cpp)
    target_link_libraries(scalar_desktop PUBLIC scalar_core Qt6::Core Qt6::Gui Qt6::Quick Qt6::QuickControls2 Qt6::Sql Qt6::Concurrent)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(Qt6 REQUIRED COMPONENTS DBus)
        target_link_libraries(scalar_desktop PUBLIC Qt6::DBus)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SYSTEM_WEBKIT REQUIRED IMPORTED_TARGET webkit2gtk-4.1 x11)
        target_sources(scalar_desktop PRIVATE src/browser/SystemBrowserLinux.cpp src/browser/SystemBrowser.h)
        add_executable(scalar-webkit-host src/browser/WebKitHost.cpp)
        target_link_libraries(scalar-webkit-host PRIVATE Qt6::Core PkgConfig::SYSTEM_WEBKIT)
        add_dependencies(scalar_desktop scalar-webkit-host)
        install(TARGETS scalar-webkit-host RUNTIME DESTINATION libexec/scalar)
    else()
        target_sources(scalar_desktop PRIVATE src/browser/SystemBrowser.cpp src/browser/SystemBrowser.h)
    endif()
    target_link_libraries(scalar_desktop PUBLIC Qt6::Network)
    if(WIN32)
        target_link_libraries(scalar_desktop PRIVATE dwmapi Qt6::GuiPrivate)
        # Only the small SDK loader is linked. The Evergreen browser runtime is
        # supplied/updated by Windows, never downloaded or packaged by Scalar.
        set(SCALAR_WEBVIEW2_SDK "" CACHE PATH "Existing Microsoft.Web.WebView2 SDK directory")
        if(NOT SCALAR_WEBVIEW2_SDK)
            include(FetchContent)
            if(POLICY CMP0135)
                cmake_policy(SET CMP0135 NEW)
            endif()
            FetchContent_Declare(scalar_webview2
                URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40
                URL_HASH SHA256=ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74)
            FetchContent_MakeAvailable(scalar_webview2)
            set(SCALAR_WEBVIEW2_SDK "${scalar_webview2_SOURCE_DIR}")
        endif()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$" OR CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64")
            set(_scalar_webview2_arch arm64)
        elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(_scalar_webview2_arch x64)
        else()
            set(_scalar_webview2_arch x86)
        endif()
        target_include_directories(scalar_desktop PRIVATE "${SCALAR_WEBVIEW2_SDK}/build/native/include")
        target_link_libraries(scalar_desktop PRIVATE
            "${SCALAR_WEBVIEW2_SDK}/build/native/${_scalar_webview2_arch}/WebView2LoaderStatic.lib"
            ole32 oleaut32 shlwapi version onecoreuap)
        install(FILES "${SCALAR_WEBVIEW2_SDK}/LICENSE.txt" "${SCALAR_WEBVIEW2_SDK}/NOTICE.txt"
            DESTINATION share/scalar/licenses/webview2-loader)
    endif()
    target_compile_definitions(scalar_desktop PRIVATE SCALAR_MATH_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/third_party/mathjax")
    target_link_libraries(scalar_desktop PUBLIC Qt6::Pdf)
    target_sources(scalar_desktop PRIVATE src/export/PdfExporter.cpp src/rendering/PageRenderer.cpp)
    target_sources(scalar_desktop PRIVATE src/canvas/CanvasGeometryTools.cpp src/recording/ConstructionRecorder.cpp src/recording/ConstructionRecorder.h src/recording/EncoderInstaller.cpp)
    target_sources(scalar_desktop PRIVATE src/canvas/CanvasImageEditing.cpp)
    target_sources(scalar_desktop PRIVATE src/canvas/CanvasFragments.cpp)
    target_sources(scalar_desktop PRIVATE src/tools/RegionFill.cpp)
    target_sources(scalar_desktop PRIVATE src/app/Branding.cpp src/app/Branding.h)
    target_sources(scalar_desktop PRIVATE src/rendering/TextFormatting.cpp src/rendering/CodeHighlighting.cpp)
    target_sources(scalar_desktop PRIVATE src/rendering/ShapeRasterCache.cpp)
    target_compile_definitions(scalar_desktop PUBLIC SCALAR_HAVE_QT_PDF=1)
    find_package(Qt6 6.4 QUIET COMPONENTS Svg)
    if(TARGET Qt6::Svg)
        target_link_libraries(scalar_desktop PUBLIC Qt6::Svg)
        target_compile_definitions(scalar_desktop PUBLIC SCALAR_HAVE_QT_SVG=1)
    endif()
    # Optional fallback for installations without Qt's WEBP image-format plugin.
    find_path(SCALAR_WEBP_INCLUDE_DIR webp/decode.h)
    find_library(SCALAR_WEBP_LIBRARY NAMES webp)
    if(SCALAR_WEBP_INCLUDE_DIR AND SCALAR_WEBP_LIBRARY)
        target_include_directories(scalar_desktop PRIVATE ${SCALAR_WEBP_INCLUDE_DIR})
        target_link_libraries(scalar_desktop PRIVATE ${SCALAR_WEBP_LIBRARY})
        target_compile_definitions(scalar_desktop PRIVATE SCALAR_HAVE_WEBP=1)
    endif()
    qt_add_executable(scalar src/app/main.cpp)
    if(WIN32)
        enable_language(RC)
        configure_file(packaging/scalar.rc.in scalar.rc @ONLY)
        # Ninja's resource scanner does not reliably track files referenced by
        # ICON directives. Recompile the resource whenever the artwork changes.
        set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/scalar.rc" PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/scalar.ico")
        target_sources(scalar PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/scalar.rc")
        get_target_property(_scalar_qt_core_type Qt6::Core TYPE)
        if(_scalar_qt_core_type STREQUAL "SHARED_LIBRARY")
            # Shared QML plugins are deployed by windeployqt from qml/.
            # Avoid scanning the bundled MathJax JavaScript at configure time.
            set_target_properties(scalar PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
        endif()
    endif()
    qt_add_resources(scalar_desktop text_fonts PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
        assets/fonts/LobsterTwo-Regular.otf assets/fonts/LobsterTwo-Italic.otf
        assets/fonts/LobsterTwo-Bold.otf assets/fonts/LobsterTwo-OFL.txt
        assets/fonts/lmroman10-regular.otf assets/fonts/lmroman10-italic.otf
        assets/fonts/lmroman10-bold.otf assets/fonts/lmroman10-bolditalic.otf
        assets/fonts/LatinModern-GUST-LICENSE.txt assets/fonts/LatinModern-README.txt
        assets/fonts/LatinModern-MANIFEST.txt)
    target_link_libraries(scalar PRIVATE scalar_desktop)
    target_compile_definitions(scalar PRIVATE SCALAR_VERSION="${PROJECT_VERSION}")
    file(GLOB_RECURSE SCALAR_QML CONFIGURE_DEPENDS qml/*.qml qml/qmldir qml/theme/qmldir)
    list(APPEND SCALAR_QML "${CMAKE_CURRENT_SOURCE_DIR}/icon.png")
    list(APPEND SCALAR_QML "${CMAKE_CURRENT_SOURCE_DIR}/assets/donations/pix.png")
    qt_add_resources(scalar ui PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${SCALAR_QML})
    set_target_properties(scalar PROPERTIES WIN32_EXECUTABLE TRUE MACOSX_BUNDLE FALSE)
    if(UNIX AND NOT APPLE)
        # Git ships /usr/bin/scalar. Keep the development target name while
        # installing the whiteboard under its own command, without replacing Git.
        install(PROGRAMS "$<TARGET_FILE:scalar>" DESTINATION bin RENAME scalar-whiteboard)
    else()
        install(TARGETS scalar RUNTIME DESTINATION bin)
    endif()
    if(WIN32)
        set(SCALAR_QPDF_ROOT "" CACHE PATH "Root of the extracted Windows QPDF distribution")
        if(SCALAR_QPDF_ROOT)
            file(GLOB _scalar_qpdf_dlls "${SCALAR_QPDF_ROOT}/bin/*.dll")
            add_custom_command(TARGET scalar POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:scalar>/qpdf"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${SCALAR_QPDF_ROOT}/bin/qpdf.exe" ${_scalar_qpdf_dlls} "$<TARGET_FILE_DIR:scalar>/qpdf"
                VERBATIM)
            install(DIRECTORY "${SCALAR_QPDF_ROOT}/bin/" DESTINATION bin/qpdf
                    FILES_MATCHING PATTERN "qpdf.exe" PATTERN "*.dll")
            install(FILES "${SCALAR_QPDF_ROOT}/share/doc/qpdf/manual-html/license.html"
                    DESTINATION share/scalar/qpdf)
        endif()
    endif()
    # A new artwork name prevents desktops from reusing a cached older icon.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/icon.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/scalar.desktop")
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/icon.png" _scalar_icon_hash)
    set(_scalar_icon_name "scalar-${_scalar_icon_hash}")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/packaging/scalar.desktop" _scalar_desktop_entry)
    string(REPLACE "Icon=scalar\n" "Icon=${_scalar_icon_name}\n" _scalar_desktop_entry "${_scalar_desktop_entry}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scalar.desktop" CONTENT "${_scalar_desktop_entry}" @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/scalar.desktop" DESTINATION share/applications)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/icon.png" DESTINATION share/pixmaps RENAME "${_scalar_icon_name}.png")
    if(UNIX AND NOT APPLE)
        install(FILES packaging/scalar-mime.xml DESTINATION share/mime/packages RENAME scalar.xml)
        install(FILES icon.png DESTINATION share/icons/hicolor/scalable/mimetypes RENAME application-x-scalar.png)
    endif()
    find_package(Python3 3.12 QUIET COMPONENTS Interpreter)
    if(Python3_FOUND)
        option(SCALAR_PREPARE_MATH "Automatically prepare offline math dependencies during development builds" ON)
        if(SCALAR_PREPARE_MATH)
            add_custom_target(prepare_math_default ALL
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_math.py" --allow-unavailable
                VERBATIM COMMENT "Automatically preparing local math dependencies (development build)")
        endif()
        add_custom_target(math_runtime
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/prepare_math.py"
            VERBATIM COMMENT "Preparing the bundled offline MathJax and Node runtime")
        configure_file(cmake/InstallMath.cmake.in InstallMath.cmake @ONLY)
        install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallMath.cmake")
        install(DIRECTORY third_party/mathjax/ DESTINATION share/scalar/math USE_SOURCE_PERMISSIONS
            PATTERN "package-lock.json" EXCLUDE
            PATTERN "scalar-offline-math" EXCLUDE
            # MathJax's build sources are unused by the bundled JS runtime and
            # exceed NSIS's Windows path limit when staged inside the project.
            PATTERN "mathjax-full/components" EXCLUDE
            PATTERN "mathjax-full/ts" EXCLUDE
            # Scalar loads the CommonJS js/ modules, not browser bundles.
            PATTERN "mathjax-full/es5" EXCLUDE
            PATTERN "*.map" EXCLUDE
            PATTERN "*.d.ts" EXCLUDE)
    else()
        install(CODE "message(FATAL_ERROR \"Python 3.12 is required on the packaging machine to prepare the offline math runtime.\")")
    endif()
    # End users receive the offline MathJax/Node runtime below.  Native packages
    # also either resolve the platform runtimes (DEB) or deploy them beside the
    # executable (Windows), so no development dependencies are needed after install.
    if(WIN32)
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
        set(CMAKE_INSTALL_UCRT_LIBRARIES TRUE)
        include(InstallRequiredSystemLibraries)
        get_target_property(_scalar_qmake Qt6::qmake IMPORTED_LOCATION)
        if(_scalar_qmake)
            get_filename_component(_scalar_qt_bin "${_scalar_qmake}" DIRECTORY)
            find_program(SCALAR_WINDEPLOYQT_EXECUTABLE NAMES windeployqt HINTS "${_scalar_qt_bin}")
        endif()
        if(NOT SCALAR_WINDEPLOYQT_EXECUTABLE)
            message(FATAL_ERROR "windeployqt from the selected Qt kit is required to package Scalar for Windows.")
        endif()
        configure_file(cmake/InstallWindowsQt.cmake.in InstallWindowsQt.cmake @ONLY)
        install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallWindowsQt.cmake")
    endif()

    set(CPACK_PACKAGE_NAME "Scalar")
    # Preserve quotes and backslashes in the custom NSIS finish-page actions.
    set(CPACK_VERBATIM_VARIABLES TRUE)
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/packages")
    set(CPACK_PACKAGE_VENDOR "Scalar")
    set(CPACK_PACKAGE_CONTACT "Scalar maintainers")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Offline whiteboard for notes, geometry, PDFs and LaTeX")
    set(CPACK_PACKAGE_EXECUTABLES "scalar;Scalar")
    if(WIN32)
        set(CPACK_GENERATOR "NSIS;ZIP")
        # Pinned shortcuts keep the executable path. Never include the release
        # version in the install directory or upgrade/uninstall registry key.
        set(CPACK_PACKAGE_INSTALL_DIRECTORY "Scalar")
        set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "Scalar")
        set(CPACK_NSIS_COMPRESSOR "/SOLID lzma")
        set(CPACK_NSIS_DISPLAY_NAME "Scalar")
        set(CPACK_NSIS_PACKAGE_NAME "Scalar")
        set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
        set(CPACK_NSIS_MODIFY_PATH OFF)
        set(CPACK_NSIS_INSTALLED_ICON_NAME "bin/scalar.exe")
        set(CPACK_NSIS_EXECUTABLES_DIRECTORY "bin")
        # NSIS shows a checked Run Scalar option on the final installer page.
        set(CPACK_NSIS_MUI_FINISHPAGE_RUN "scalar.exe")
        # Use Modern UI's second finish-page checkbox for the desktop shortcut.
        set(CPACK_NSIS_DEFINES [=[
Unicode True
!define MUI_FINISHPAGE_RUN_TEXT "$(ScalarLaunch)"
!define MUI_FINISHPAGE_SHOWREADME ""
!define MUI_FINISHPAGE_SHOWREADME_TEXT "$(ScalarShortcut)"
!define MUI_FINISHPAGE_SHOWREADME_FUNCTION ScalarCreateDesktopShortcut
Function ScalarCreateDesktopShortcut
  CreateShortCut "$DESKTOP\Scalar.lnk" "$INSTDIR\bin\scalar.exe" "" "$INSTDIR\bin\scalar.exe" 0
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  System::Call 'shell32::SHChangeNotify(i 0x2000, i 0x1005, w "$DESKTOP\Scalar.lnk", p 0)'
FunctionEnd
]=])
        set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS [=[
  WriteRegStr SHCTX "Software\Classes\Scalar.Board" "" "$(ScalarBoard)"
  WriteRegStr SHCTX "Software\Classes\Scalar.Board\DefaultIcon" "" '"$INSTDIR\bin\scalar.exe",0'
  WriteRegStr SHCTX "Software\Classes\Scalar.Board\shell\open\command" "" '"$INSTDIR\bin\scalar.exe" "%1"'
  WriteRegStr SHCTX "Software\Classes\.scalar\OpenWithProgids" "Scalar.Board" ""
  ReadRegStr $0 SHCTX "Software\Classes\.scalar" ""
  StrCmp $0 "" 0 +2
  WriteRegStr SHCTX "Software\Classes\.scalar" "" "Scalar.Board"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  System::Call 'shell32::SHChangeNotify(i 0x2000, i 0x1005, w "$INSTDIR\bin\scalar.exe", p 0)'
]=])
        set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [=[
  ReadRegStr $0 SHCTX "Software\Classes\.scalar" ""
  StrCmp $0 "Scalar.Board" 0 +2
  DeleteRegValue SHCTX "Software\Classes\.scalar" ""
  DeleteRegValue SHCTX "Software\Classes\.scalar\OpenWithProgids" "Scalar.Board"
  DeleteRegKey SHCTX "Software\Classes\Scalar.Board"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  Delete "$DESKTOP\Scalar.lnk"
]=])
        include(cmake/LocalizeWindowsInstaller.cmake)
        scalar_localize_windows_installer()
    elseif(UNIX AND NOT APPLE)
        set(CPACK_GENERATOR "DEB;TGZ")
        set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Scalar maintainers")
        set(CPACK_DEBIAN_PACKAGE_SECTION "education")
        set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
        set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        # QML imports and image codecs are loaded at runtime and are therefore
        # not visible to dpkg-shlibdeps; declare them explicitly for apt.
        set(CPACK_DEBIAN_PACKAGE_DEPENDS "libwebkit2gtk-4.1-0, xwayland, libqt6sql6-sqlite, qt6-image-formats-plugins, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-dialogs, qml6-module-qt-labs-folderlistmodel, qml6-module-qtquick-shapes, qml6-module-qtquick-templates, qml6-module-qtquick-window, qml6-module-qtqml, qml6-module-qtqml-workerscript")
        string(APPEND CPACK_DEBIAN_PACKAGE_DEPENDS ", shared-mime-info, hicolor-icon-theme, desktop-file-utils, qpdf")
        # Qt Quick Effects is optional and detected once at UI startup.
        # Do not require a package unavailable on Qt 6.4 distributions.
        set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    else()
        set(CPACK_GENERATOR "TGZ")
    endif()
    include(CPack)
    if(BUILD_TESTING)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        qt_add_executable(persistence_tests tests/persistence_tests.cpp src/persistence/ProjectStore.cpp src/persistence/Library.cpp src/documents/Backgrounds.cpp src/math/SvgValidation.cpp)
        target_link_libraries(persistence_tests PRIVATE scalar_core Qt6::Core Qt6::Gui Qt6::Sql Qt6::Test)
        add_test(NAME persistence COMMAND persistence_tests)
        qt_add_executable(desktop_tests tests/desktop_tests.cpp)
        if(WIN32 AND _scalar_qt_core_type STREQUAL "SHARED_LIBRARY")
            set_target_properties(desktop_tests PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
        endif()
        target_link_libraries(desktop_tests PRIVATE scalar_desktop Qt6::Test)
        qt_add_resources(desktop_tests test_ui PREFIX "/" BASE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${SCALAR_QML})
        qt_add_executable(trash_tests tests/trash_tests.cpp src/persistence/TrashStore.cpp src/persistence/Library.cpp)
        target_include_directories(trash_tests PRIVATE src)
        target_link_libraries(trash_tests PRIVATE Qt6::Core Qt6::Sql Qt6::Test)
        add_test(NAME trash COMMAND trash_tests)
        qt_add_executable(math_tests tests/math_tests.cpp)
        target_link_libraries(math_tests PRIVATE scalar_desktop Qt6::Test)
        add_test(NAME math COMMAND math_tests)
        qt_add_executable(pdf_tests tests/pdf_tests.cpp)
        if(WIN32 AND _scalar_qt_core_type STREQUAL "SHARED_LIBRARY")
            set_target_properties(math_tests pdf_tests PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
        endif()
        target_link_libraries(pdf_tests PRIVATE scalar_desktop Qt6::Test)
        add_test(NAME pdf COMMAND pdf_tests)
        set_tests_properties(pdf PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)
        set_tests_properties(math PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
        add_test(NAME desktop COMMAND desktop_tests)
        set_tests_properties(desktop PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/test-data" TIMEOUT 180)
        foreach(screen IN ITEMS home editor)
            if(screen STREQUAL "editor")
                set(smoke_options --editor)
            else()
                set(smoke_options)
            endif()
            add_test(NAME smoke_${screen} COMMAND scalar --smoke-test ${smoke_options})
            set_tests_properties(smoke_${screen} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/smoke-${screen}" TIMEOUT 15)
        endforeach()
    endif()
endif()
