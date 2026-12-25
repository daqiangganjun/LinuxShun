cmake_minimum_required(VERSION 3.21)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../../CMakeLists.txt")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../CMakeLists.txt" version_line REGEX "^ +VERSION [0-9]+\\.[0-9]+\\.[0-9]+" LIMIT_COUNT 1)
string(STRIP "${version_line}" version_line)
string(REPLACE "VERSION " "" upstream_version "${version_line}")
project(WinShun VERSION ${upstream_version} LANGUAGES C CXX)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(QT_SKIP_AUTO_PLUGIN_INCLUSION ON)
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.10.2 EXACT REQUIRED COMPONENTS Test Core CorePrivate Gui GuiPrivate Qml Quick Sql Svg Network)
qt_standard_project_setup(REQUIRES 6.8)

get_filename_component(repo "../.." ABSOLUTE)
set(src ${repo}/src)
set(core ${src}/core)
set(app ${src}/app)
configure_file(${repo}/cmake/Version.h.in Version.h @ONLY)
add_compile_options(-ffunction-sections -fdata-sections "-ffile-prefix-map=${repo}=."
    "$<$<CONFIG:Release>:-O2>")
add_link_options(-Wl,--gc-sections -Wl,-z,defs)
add_compile_definitions(QT_NO_CAST_FROM_ASCII QT_NO_URL_CAST_FROM_STRING)
set(port "${CMAKE_CURRENT_SOURCE_DIR}")
set(generated "${CMAKE_CURRENT_BINARY_DIR}")
set(CMAKE_AUTOGEN_PARALLEL 2)
include_directories("${generated}")
enable_testing()

file(WRITE "${generated}/upstream-blocks.tsv" "")
add_test(NAME upstream_gaps COMMAND python3 "${port}/check-upstream.py" --build-dir "${generated}")
add_test(NAME linux_translations COMMAND python3 "${port}/check-translations.py" --build-dir "${generated}")

# 部分纯函数与 Win32 实现同文件。只共享指定的定义，锚点变化时配置失败。
function(upstream_block output file first after)
    if(output STREQUAL "cleanName")
        file(CONFIGURE OUTPUT "${generated}/cleanName.inc" CONTENT "// AppCatalog.cpp\n")
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" code)
    string(FIND "${code}" "${first}" begin)
    string(FIND "${code}" "${after}" end)
    if(begin LESS 0 OR end LESS_EQUAL begin)
        message(FATAL_ERROR "Review portable definitions in ${file} (${first})")
    endif()
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${code}" ${begin} ${length} body)
    file(CONFIGURE OUTPUT "${generated}/${output}.inc" CONTENT "${body}" @ONLY)
    # 记录调用展开后的锚点，检查时从当前源码重新定位，不能沿用旧行号。
    file(RELATIVE_PATH relative "${repo}" "${file}")
    string(HEX "${first}" start_hex)
    string(HEX "${after}" end_hex)
    file(APPEND "${generated}/upstream-blocks.tsv" "${relative}\t${start_hex}\t${end_hex}\n")
endfunction()

# 快捷键录制时暂停全局快捷键。主程序的协议代码已由剪贴板连选生成。
function(winshun_recorder_keys target)
    target_sources(${target} PRIVATE "${port}/RecorderInhibit.cpp")
    target_link_libraries(${target} PRIVATE Qt6::GuiPrivate -l:libwayland-client.so.0)
    if(target STREQUAL "WinShun")
        return()
    endif()
    set(wayland "${repo}/build/deps/kde/usr")
    set(xml "${wayland}/share/wayland-protocols/unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml")
    set(base "${CMAKE_CURRENT_BINARY_DIR}/recorder-${target}")
    add_custom_command(OUTPUT "${base}/recorder-inhibit.h" "${base}/recorder-inhibit.c"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${base}"
        COMMAND "${wayland}/bin/wayland-scanner" client-header "${xml}" "${base}/recorder-inhibit.h"
        COMMAND "${wayland}/bin/wayland-scanner" private-code "${xml}" "${base}/recorder-inhibit.c"
        DEPENDS "${xml}" VERBATIM)
    target_sources(${target} PRIVATE "${base}/recorder-inhibit.h" "${base}/recorder-inhibit.c")
    target_include_directories(${target} PRIVATE "${base}" "${wayland}/include")
endfunction()

include(${repo}/cmake/Download.cmake)
winshun_configure_mirrors("${CMAKE_CURRENT_BINARY_DIR}/GitHubMirrors.h")
add_library(miniz STATIC ${repo}/third_party/miniz/miniz.c)
file(GLOB zstd CONFIGURE_DEPENDS "${repo}/third_party/zstd/common/*.c" "${repo}/third_party/zstd/decompress/*.c" "${repo}/third_party/zstd/compress/*.c")
add_library(zstd_full STATIC ${zstd})
target_compile_definitions(zstd_full PRIVATE ZSTD_DISABLE_ASM)
target_include_directories(zstd_full PRIVATE ${repo}/third_party/zstd)

include(brand/Brand.cmake)
include(ScaledQml.cmake)
add_custom_target(screen_scale_check ALL
    COMMAND python3 "${port}/check-screen-scale.py" --build-dir "${generated}" VERBATIM)
add_test(NAME screen_scale COMMAND python3 "${port}/check-screen-scale.py" --build-dir "${generated}")
add_subdirectory(compat)
add_subdirectory(core)
add_subdirectory(desktop)
add_subdirectory(network)
include(Catalogs.cmake)
include(IndexRuntime.cmake)
add_subdirectory(capture)
add_subdirectory(app)
add_subdirectory(preview)
add_subdirectory(plugins)
add_subdirectory(gestures)
include(Integration.cmake)
include(ParallelTests.cmake)
add_subdirectory(cli)
# 对含有实际不变量的核心代码保留断言。
set_source_files_properties("${core}/FileIndex.cpp" DIRECTORY "${port}/core" PROPERTIES COMPILE_OPTIONS "-UNDEBUG")
target_compile_options(tst_core_index PRIVATE -UNDEBUG)
foreach(header QFile QDir QTimer QQuickWindow QQmlEngine QJsonObject)
    target_precompile_headers(WinShun PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:<${header}$<ANGLE-R>>")
endforeach()
target_precompile_headers(wscore PRIVATE <QString> <QFile> <QDir> <QTimer> <vector> <functional> <thread>)
target_precompile_headers(wscapture PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:<QFile$<ANGLE-R>>"
    "$<$<COMPILE_LANGUAGE:CXX>:<QQuickWindow$<ANGLE-R>>")

include(packaging/Package.cmake)
include(integration/Integration.cmake)
include(packaging/Runtime.cmake)

if(NOT "$ENV{LINUXSHUN_PACKAGE}" STREQUAL "1")
install(CODE [=[
    set(data "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/share")
    foreach(type mime applications)
        if(type STREQUAL "mime")
            set(refresh update-mime-database)
        else()
            set(refresh update-desktop-database)
        endif()
        execute_process(COMMAND "${refresh}" "${data}/${type}" RESULT_VARIABLE rc)
        if(NOT rc EQUAL 0)
            message(WARNING "Please run ${refresh} on ${data}/${type}")
        endif()
    endforeach()
]=])
endif()

# 插件和主程序的界面在任何测试里报脚本错误都算失败，免得缺注册的类型只在点到那一行时才暴露。
function(winshun_fail_on_script_errors directory)
    get_property(tests DIRECTORY "${directory}" PROPERTY TESTS)
    foreach(test IN LISTS tests)
        set_property(TEST "${test}" DIRECTORY "${directory}" APPEND PROPERTY FAIL_REGULAR_EXPRESSION
            "[.]qml:[0-9]+[^\n]*(ReferenceError|TypeError)")
    endforeach()
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        winshun_fail_on_script_errors("${child}")
    endforeach()
endfunction()
winshun_fail_on_script_errors("${CMAKE_CURRENT_SOURCE_DIR}")

# 插件程序、命令行和 AI 说明里直接写在代码里的名称。
brand_sources(app/AppAi.cpp app/AppPlugins.cpp app/DropPie.cpp app/PluginSettings.cpp app/main.cpp archive-plugin/main.cpp capture-plugin/PluginMain.cpp
    cloudbackup-plugin/Cloud.cpp cloudbackup-plugin/main.cpp devtools-plugin/DevMain.cpp expander-plugin/main.cpp explorer-tabs-plugin/main.cpp
    gestures-plugin/Gesture.cpp gestures-plugin/main.cpp gestures-plugin/editor/EditorMain.cpp kill-plugin/main.cpp
    localsend-plugin/main.cpp mcp/McpTools.cpp mic-feedback-plugin/main.cpp modelview-plugin/ModelsMain.cpp
    ocr-search-plugin/OcrMain.cpp plugin/AiBridge.cpp plugin/Host.cpp plugin/Manifest.cpp plugin/Programs.cpp plugin/Updates.cpp
    semantic-plugin/main.cpp switches-plugin/platform/SwitchKeepAwake.cpp topmost-plugin/main.cpp
    "${repo}/tests/tst_cli.cpp" "${CMAKE_BINARY_DIR}/cli/tst_mcp.cpp" "${CMAKE_BINARY_DIR}/app/upstream/tst_plugin.cpp")
