add_library(linux_compat INTERFACE)
target_sources(linux_compat INTERFACE Unsupported.h windows.h winhttp.h objidl.h objbase.h mmsystem.h wrl/client.h)
target_include_directories(linux_compat INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
