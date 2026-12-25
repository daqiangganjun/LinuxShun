# 由 app/LinuxSources.cmake 在译文目录之后引入，测试用同一份 .qm。
add_executable(brand_test "${BRAND_DIR}/BrandTest.cpp")
target_include_directories(brand_test PRIVATE "${app}")
target_link_libraries(brand_test PRIVATE Qt6::Test)
qt_add_resources(brand_test brand_translations PREFIX /i18n BASE "${CMAKE_CURRENT_BINARY_DIR}/linux" FILES ${catalogs})
add_test(NAME brand_translator COMMAND brand_test)
set_tests_properties(brand_translator PROPERTIES TIMEOUT 20)
add_test(NAME brand_texts COMMAND python3 "${BRAND_DIR}/check.py" --build-dir "${generated}")
set_tests_properties(brand_texts PROPERTIES TIMEOUT 30)
