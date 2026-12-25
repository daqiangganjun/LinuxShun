# 名称、作者和主页只在 Brand.h 里写一次，构建脚本从那里取。
set(BRAND_DIR "${CMAKE_CURRENT_LIST_DIR}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BRAND_DIR}/Brand.h")
file(STRINGS "${BRAND_DIR}/Brand.h" lines REGEX "^inline constexpr auto k")
foreach(line IN LISTS lines)
    string(REGEX MATCH "k([A-Za-z]+) = \"([^\"]+)\"" found "${line}")
    string(TOUPPER "${CMAKE_MATCH_1}" key)
    set(BRAND_${key} "${CMAKE_MATCH_2}")
endforeach()

# 节日主题按上游的文件名取带装饰的图标，Linux 版用同一张新图标。
foreach(season IN ITEMS christmas spring)
    configure_file("${BRAND_DIR}/logo.png" "${CMAKE_BINARY_DIR}/brand/logo-${season}.png" COPYONLY)
endforeach()

# 以 qrc:/branding/logo.svg 提供程序图标。
function(brand_logo target resource)
    set_source_files_properties("${BRAND_DIR}/logo.svg" PROPERTIES QT_RESOURCE_ALIAS logo.svg)
    qt_add_resources(${target} ${resource} PREFIX /branding FILES "${BRAND_DIR}/logo.svg")
endfunction()
