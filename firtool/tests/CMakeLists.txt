# The Rocket SDK ships a different LLVM ABI. Use the compiler's LLVM instead.
if(NOT LLVM_VERSION_MAJOR EQUAL 21 OR NOT TARGET LLVM)
  message(FATAL_ERROR "CPPHDL_MAKE_FIRTOOL requires an installed LLVM 21 with libLLVM")
endif()
find_package(MLIR ${LLVM_PACKAGE_VERSION} EXACT REQUIRED CONFIG
  HINTS "${LLVM_INSTALL_PREFIX}/lib/cmake/mlir")

include(ExternalProject)
find_package(Git REQUIRED)
set(patch "${CMAKE_CURRENT_SOURCE_DIR}/../firrtl_cpphdl.patch")
set(real_patch "${CMAKE_CURRENT_SOURCE_DIR}/../firrtl_cpphdl_real_params.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${patch}" "${real_patch}")
file(SHA256 "${patch}" exporter_hash)
file(SHA256 "${real_patch}" real_hash)
string(SHA256 patch_hash "${exporter_hash}${real_hash}")
set(prefix "${CMAKE_CURRENT_BINARY_DIR}/circt-${patch_hash}")
set(circt_libs)
foreach(component Exportcpphdl Seq Comb HW Support)
  list(APPEND circt_libs "${prefix}/build/lib/libCIRCT${component}.a")
endforeach()
# Changing the patch must start from pristine CIRCT sources.
set(firtool "${prefix}/build/bin/firtool")
set(post_link)
if(CPPHDL_OBJCOPY AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(post_link COMMAND "${CPPHDL_OBJCOPY}" --remove-section=.note.gnu.property "${firtool}")
endif()
ExternalProject_Add(emitter_circt
  URL https://codeload.github.com/llvm/circt/tar.gz/5ee54acb0538127525527f334caa5cec7f3d286c
  URL_HASH SHA256=afcaabeb6becb5a5ad6366eb54b7670563c7132e8d84bc11603371ec06f31581
  PREFIX "${prefix}"
  BINARY_DIR "${prefix}/build"
  # The shared exporter patch also targets Chipyard's older firtool.cpp.
  PATCH_COMMAND "${GIT_EXECUTABLE}" init -q
    COMMAND "${GIT_EXECUTABLE}" apply -C0 "${patch}"
    COMMAND "${GIT_EXECUTABLE}" apply "${real_patch}"
  CMAKE_ARGS
    "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DLLVM_DIR=${LLVM_DIR}" "-DMLIR_DIR=${MLIR_DIR}"
    -DLLVM_LINK_LLVM_DYLIB=ON -DCMAKE_BUILD_TYPE=Release
    "-DCMAKE_CXX_FLAGS_RELEASE=-O0 -DNDEBUG"
  BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target firtool ${post_link}
  BUILD_BYPRODUCTS ${circt_libs} "${firtool}"
  INSTALL_COMMAND "")
ExternalProject_Get_Property(emitter_circt SOURCE_DIR BINARY_DIR)

# Use the same shared C++ runtime as libMLIR and libLLVM.
set(CMAKE_CXX_LINK_FLAGS "")
add_executable(firtool_emitter_support EmitterDriver.cpp)
add_dependencies(firtool_emitter_support emitter_circt)
target_include_directories(firtool_emitter_support SYSTEM PRIVATE
  "${SOURCE_DIR}/include" "${BINARY_DIR}/include" ${MLIR_INCLUDE_DIRS})
target_compile_options(firtool_emitter_support PRIVATE -fno-rtti)
target_link_libraries(firtool_emitter_support PRIVATE ${circt_libs} MLIR LLVM)
add_executable(firtool_firrtl_checks FirrtlChecks.cpp)
target_link_libraries(firtool_firrtl_checks PRIVATE LLVM)
add_dependencies(firtool_firrtl_checks emitter_circt ${CPPHDL_TEST_TARGET})
cpphdl_strip_test_executable_properties()
add_test(NAME firtool_emitter_support COMMAND firtool_emitter_support)
add_test(NAME firtool_external_parameters COMMAND firtool_firrtl_checks "${firtool}" ExternalParameters)
add_test(NAME firtool_wide_multiply COMMAND firtool_firrtl_checks "${firtool}" WideMultiply
  "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>")
set_tests_properties(firtool_emitter_support firtool_external_parameters firtool_wide_multiply
  PROPERTIES TIMEOUT 180 LABELS "firtool;rtl")
