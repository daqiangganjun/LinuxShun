find_package(Qt6 REQUIRED COMPONENTS DBus)
# 网络共享的平台实现。核心只依赖 RemoteFs.h 和 Login.h 里的接口，测试可以换成替身。
set(prefix "${repo}/build/deps/net")
execute_process(COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/dependencies.sh" "${prefix}" COMMAND_ERROR_IS_FATAL ANY)
add_library(linux_network STATIC RemoteCopy.cpp Install.cpp Dav.cpp Smb.cpp Logins.cpp NetworkState.cpp RemoteFs.h Login.h)
target_include_directories(linux_network PUBLIC .)
target_include_directories(linux_network PRIVATE ${app})
# libsmbclient 在运行时由独立的连接进程加载，编译只用头文件。
add_executable(LinuxShunSmb SmbHelper.cpp SmbProtocol.h)
target_link_libraries(LinuxShunSmb PRIVATE Qt6::Core linux_compat ${CMAKE_DL_LIBS})
set_target_properties(LinuxShunSmb PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin" INSTALL_RPATH "$ORIGIN/../lib/linuxshun")
install(TARGETS LinuxShunSmb RUNTIME DESTINATION bin)
add_dependencies(linux_network LinuxShunSmb)
target_include_directories(LinuxShunSmb SYSTEM PRIVATE "${prefix}/libsmbclient-dev/usr/include/samba-4.0")
target_link_libraries(linux_network PUBLIC wscore desktop_secrets Qt6::Network Qt6::DBus PRIVATE ${CMAKE_DL_LIBS})

execute_process(COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/dependencies.sh" "${prefix}" server COMMAND_ERROR_IS_FATAL ANY)
add_executable(network_test NetworkTest.cpp)
set_target_properties(network_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${generated}/bin")
target_link_libraries(network_test PRIVATE linux_network Qt6::Test)
foreach(part IN ITEMS
        "protocols addresses listAndRead signIn refusedOrForbidden serverShares contents copies withoutLibrary"
        "shares rootFailures indexSmb indexReadOnlyAndServer indexDav stopWhileHung"
        "large tenThousand")
    separate_arguments(part)
    list(POP_FRONT part name)
    add_test(NAME network_${name} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/network-test.sh" "$<TARGET_FILE:network_test>" "${prefix}/samba" ${part})
    set_tests_properties(network_${name} PROPERTIES TIMEOUT 90)
endforeach()
add_executable(network_state_test NetworkStateTest.cpp)
target_link_libraries(network_state_test PRIVATE linux_network Qt6::Test)
target_include_directories(network_state_test PRIVATE ${app})
add_test(NAME network_state COMMAND network_state_test)

add_executable(mounted_test MountedTest.cpp)
target_link_libraries(mounted_test PRIVATE linux_network Qt6::Test)
add_test(NAME mounted_folders COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/mounted-test.sh" "$<TARGET_FILE:mounted_test>")
set_tests_properties(mounted_folders PROPERTIES TIMEOUT 90 SKIP_RETURN_CODE 77)

foreach(part IN ITEMS add away restart missing)
    add_test(NAME share_session_${part} COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/share-session.sh" "${CMAKE_BINARY_DIR}" "${prefix}/samba" ${part})
    set_tests_properties(share_session_${part} PROPERTIES TIMEOUT 240)
endforeach()
