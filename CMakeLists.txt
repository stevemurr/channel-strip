cmake_minimum_required(VERSION 3.22)
project(ChannelStrip VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(STRIP_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
add_compile_options(-Wall -Wextra -Wpedantic)
if(STRIP_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -DSTRIP_SANITIZED)
  add_link_options(-fsanitize=address,undefined)
endif()
if(NOT APPLE)
  message(FATAL_ERROR "Channel Strip builds on macOS (arm64) for now: its editor is Cocoa and ONNX Runtime is pinned per platform.")
endif()
if(NOT CMAKE_OSX_ARCHITECTURES)
  set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "" FORCE)
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ONNX Runtime (SHA-pinned prebuilt), for the neural Auto EQ.
include(cmake/FetchOnnxRuntime.cmake)

add_library(strip_core STATIC src/Gate.cpp src/Ott.cpp src/Clipper.cpp src/Sections.cpp src/AutoEq.cpp src/Chain.cpp
  src/axon/meta.cpp)
target_include_directories(strip_core PUBLIC src)
target_include_directories(strip_core SYSTEM PRIVATE ${ONNXRUNTIME_INCLUDE_DIR} third_party/json)
# ONNX Runtime is NOT linked: AutoEq opens its dylib at activation (see src/AutoEq.cpp). Only its headers are needed.
set_target_properties(strip_core PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 17)
add_library(strip_editor STATIC src/Editor.mm src/ui/Widgets.mm src/ui/Graphs.mm)
target_compile_options(strip_editor PRIVATE -fobjc-arc)
target_include_directories(strip_editor PUBLIC src)
target_link_libraries(strip_editor PUBLIC strip_core "-framework AppKit" "-framework QuartzCore")
set_target_properties(strip_editor PROPERTIES CXX_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden)

# The plugin: a CLAP bundle with the ONNX Runtime dylib in Frameworks and the Auto EQ models in Resources.
add_library(ChannelStrip MODULE src/Plugin.cpp)
target_include_directories(ChannelStrip PRIVATE third_party/clap/include)
target_link_libraries(ChannelStrip PRIVATE strip_editor)
set_target_properties(ChannelStrip PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
  BUNDLE TRUE BUNDLE_EXTENSION clap MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in"
  BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "@loader_path/../Frameworks")
set(STRIP_BUNDLE "$<TARGET_BUNDLE_DIR:ChannelStrip>")
add_custom_command(TARGET ChannelStrip POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "${STRIP_BUNDLE}/Contents/Frameworks" "${STRIP_BUNDLE}/Contents/Resources"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DYLIB_REAL}" "${STRIP_BUNDLE}/Contents/Frameworks/"
  COMMAND ${CMAKE_COMMAND} -E create_symlink "libonnxruntime.${ORT_VERSION}.dylib" "${STRIP_BUNDLE}/Contents/Frameworks/libonnxruntime.dylib"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources" "${STRIP_BUNDLE}/Contents/Resources"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${STRIP_BUNDLE}/Contents/Resources/THIRD_PARTY_NOTICES.md"
  COMMAND codesign --force --deep --sign - "${STRIP_BUNDLE}"
  COMMENT "Staging models and ONNX Runtime into the bundle, ad-hoc signing")
install(TARGETS ChannelStrip LIBRARY DESTINATION . BUNDLE DESTINATION .)

# Tests open the ONNX Runtime library where it was fetched.
function(strip_test_target target)
  target_compile_definitions(${target} PRIVATE STRIP_RESOURCES="${CMAKE_CURRENT_SOURCE_DIR}/resources" STRIP_RUNTIME="${ONNXRUNTIME_ROOT}/lib")
endfunction()

include(CTest)
if(BUILD_TESTING)
  foreach(name Parameters Dynamics Sections Chain)
    add_executable(${name}_tests tests/${name}Tests.cpp)
    target_link_libraries(${name}_tests PRIVATE strip_core)
    strip_test_target(${name}_tests)
    add_test(NAME ${name} COMMAND ${name}_tests)
  endforeach()
  # Axon's own tests for the DSP ported from it, run against the ported copies.
  foreach(name amek_eq pultec_eq ssl_channel_eq iir_filterbank_eq)
    add_executable(axon_${name}_test tests/axon/test_${name}.cpp)
    # Axon's tests are written with assert(): they must not be compiled out by Release's NDEBUG, or they would pass by not testing.
    target_compile_options(axon_${name}_test PRIVATE -UNDEBUG -Wno-unused-variable -Wno-unused-function)
    add_test(NAME axon_${name} COMMAND axon_${name}_test)
  endforeach()
  add_executable(plugin_tests tests/PluginTests.cpp src/Plugin.cpp)
  target_include_directories(plugin_tests PRIVATE third_party/clap/include)
  target_link_libraries(plugin_tests PRIVATE strip_editor)
  add_test(NAME plugin COMMAND plugin_tests)
  # The built bundle, opened the way a host opens it: its models and ONNX Runtime must be found from inside it.
  add_executable(bundle_tests tests/BundleTests.cpp)
  target_include_directories(bundle_tests PRIVATE third_party/clap/include)
  target_compile_definitions(bundle_tests PRIVATE STRIP_BUNDLE="$<TARGET_BUNDLE_DIR:ChannelStrip>")
  add_dependencies(bundle_tests ChannelStrip)
  add_test(NAME bundle COMMAND bundle_tests)
  add_executable(autoeq_tests tests/AutoEqTests.cpp)
  target_link_libraries(autoeq_tests PRIVATE strip_core)
  strip_test_target(autoeq_tests)
  add_test(NAME autoeq COMMAND autoeq_tests)
endif()

add_executable(editor_snapshot tools/EditorSnapshot.mm)
target_compile_options(editor_snapshot PRIVATE -fobjc-arc)
target_link_libraries(editor_snapshot PRIVATE strip_editor)
