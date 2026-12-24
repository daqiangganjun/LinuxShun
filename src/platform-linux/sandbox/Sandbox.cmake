# 第三方插件的运行方式、权限与沙箱。
set(sandbox "${port}/sandbox")
target_sources(linux_actions PRIVATE ${sandbox}/Sandbox.cpp ${sandbox}/Filter.cpp ${sandbox}/Backends.cpp
    ${sandbox}/Access.cpp ${sandbox}/Packages.cpp)
set_property(SOURCE "${src}/plugin/IndexSignature.cpp" APPEND PROPERTY
    INCLUDE_DIRECTORIES "${kde}/include" "${kde}/include/x86_64-linux-gnu")
target_link_libraries(linux_actions PUBLIC miniz -l:libcrypto.so.3)
