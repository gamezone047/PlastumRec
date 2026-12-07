cmake_minimum_required(VERSION 3.12)
project(PlastumRec LANGUAGES C CXX)
if(NOT WIN32)
  message(FATAL_ERROR "PlastumRec requires Windows 10 or later")
endif()
enable_language(RC)
add_library(PlastumRecCapture SHARED src/game_hook.cpp
  third_party/minhook/src/buffer.c third_party/minhook/src/hook.c
  third_party/minhook/src/trampoline.c third_party/minhook/src/hde/hde64.c)
target_compile_features(PlastumRecCapture PRIVATE cxx_std_17)
target_compile_definitions(PlastumRecCapture PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_link_libraries(PlastumRecCapture PRIVATE user32 d3d11 d3d12 dxgi)
set_target_properties(PlastumRecCapture PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/capture")
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set_target_properties(PlastumRecCapture PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_CURRENT_BINARY_DIR}/capture")
endforeach()
add_executable(PlastumRec WIN32 src/main.cpp src/app.rc)
add_dependencies(PlastumRec PlastumRecCapture)
set_source_files_properties(src/app.rc PROPERTIES
  COMPILE_DEFINITIONS "PLASTUMREC_CAPTURE_DLL=\"${CMAKE_CURRENT_BINARY_DIR}/capture/PlastumRecCapture.dll\""
  OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/capture/PlastumRecCapture.dll")
set_property(SOURCE src/app.rc APPEND PROPERTY OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/header-banner.png"
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/app-generated.ico"
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/logo-generated.png"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/NOTICES.txt")
target_include_directories(PlastumRec PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(PlastumRec PRIVATE cxx_std_17)
target_compile_definitions(PlastumRec PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(PlastumRec PRIVATE comctl32 ole32 oleaut32 shell32 uuid gdiplus d3d11 dxgi mfplat mf mfuuid wmcodecdspuuid winmm propsys winhttp bcrypt uxtheme dwmapi)
if(MSVC)
  target_compile_options(PlastumRec PRIVATE /W4 /EHsc /utf-8)
  # A single distributable EXE: statically link the Visual C++ runtime.
  foreach(flag CMAKE_C_FLAGS CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_RELWITHDEBINFO CMAKE_C_FLAGS_MINSIZEREL CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELEASE CMAKE_CXX_FLAGS_RELWITHDEBINFO CMAKE_CXX_FLAGS_MINSIZEREL)
    string(REPLACE "/MD" "/MT" ${flag} "${${flag}}")
  endforeach()
endif()
