# 第三方插件的运行方式、权限与沙箱。
set(sandbox "${port}/sandbox")
target_sources(linux_actions PRIVATE ${sandbox}/Sandbox.cpp ${sandbox}/Filter.cpp ${sandbox}/Backends.cpp
    ${sandbox}/Access.cpp ${sandbox}/Packages.cpp ${sandbox}/Official.cpp)
# 只有自己编译的开发构建认未签名的本地列表和测试公钥，安装包不认。
if(NOT "$ENV{LINUXSHUN_PACKAGE}" STREQUAL "1")
    target_compile_definitions(linux_actions PUBLIC LINUXSHUN_DEV_PLUGINS)
endif()
set_property(SOURCE "${src}/plugin/IndexSignature.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${kde}/include" "${kde}/include/x86_64-linux-gnu")
target_link_libraries(linux_actions PUBLIC miniz -l:libcrypto.so.3)
