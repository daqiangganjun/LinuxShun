# 桌面后端。公共实现只用 freedesktop 标准接口。
find_package(Qt6 REQUIRED COMPONENTS DBus)
add_library(desktop_common STATIC Backend.h SecretStore.h common/SecretService.cpp common/SecretService.h)
target_include_directories(desktop_common PUBLIC . SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include" "${repo}/build/deps/kde/usr/include/x86_64-linux-gnu")
target_link_libraries(desktop_common PUBLIC Qt6::Core Qt6::DBus PRIVATE -l:libcrypto.so.3)
add_executable(contract_secretstore "${renamed}/tests/desktop/contract_secretstore.cpp")
target_include_directories(contract_secretstore SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include" "${repo}/build/deps/kde/usr/include/x86_64-linux-gnu")
target_link_libraries(contract_secretstore PRIVATE desktop_common Qt6::Test -l:libcrypto.so.3)
add_test(NAME contract_secretstore COMMAND contract_secretstore)
