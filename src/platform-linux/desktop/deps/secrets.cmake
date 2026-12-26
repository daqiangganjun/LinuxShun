desktop_capability(secrets SecretStore "${desktop}/common/SecretService.cpp" "${desktop}/common/SecretService.h")
target_include_directories(desktop_secrets PUBLIC "${desktop}" SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include" "${repo}/build/deps/kde/usr/include/x86_64-linux-gnu")
target_link_libraries(desktop_secrets PRIVATE -l:libcrypto.so.3)

set(contract "${renamed}/tests/desktop/contract_secretstore.cpp")
add_executable(contract_secretstore "${contract}")
target_include_directories(contract_secretstore SYSTEM PRIVATE "${repo}/build/deps/kde/usr/include" "${repo}/build/deps/kde/usr/include/x86_64-linux-gnu")
target_link_libraries(contract_secretstore PRIVATE desktop_secrets Qt6::Test -l:libcrypto.so.3)
add_test(NAME contract_secretstore COMMAND contract_secretstore)
