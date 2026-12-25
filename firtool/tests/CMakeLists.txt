# Build only the CIRCT dialects used by the exporter. The Rocket SDK ships a
# different LLVM ABI; never import its LLVM or MLIR into the compiler build.
if(NOT LLVM_VERSION_MAJOR EQUAL 21 OR NOT TARGET LLVM)
  message(FATAL_ERROR "CPPHDL_MAKE_FIRTOOL requires an installed LLVM 21 with libLLVM")
endif()
find_package(MLIR ${LLVM_PACKAGE_VERSION} EXACT REQUIRED CONFIG
  HINTS "${LLVM_INSTALL_PREFIX}/lib/cmake/mlir")

include(ExternalProject)
set(circt_libs)
foreach(component Seq Comb HW Support)
  list(APPEND circt_libs "${CMAKE_CURRENT_BINARY_DIR}/circt-build/lib/libCIRCT${component}.a")
endforeach()
# CIRCTSeq depends on Comb, HW and Support. Build those archives without
# configuring CIRCT's LLVM build options in the parent project.
ExternalProject_Add(emitter_circt
  URL https://codeload.github.com/llvm/circt/tar.gz/5ee54acb0538127525527f334caa5cec7f3d286c
  URL_HASH SHA256=afcaabeb6becb5a5ad6366eb54b7670563c7132e8d84bc11603371ec06f31581
  BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/circt-build"
  CMAKE_ARGS
    "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DLLVM_DIR=${LLVM_DIR}" "-DMLIR_DIR=${MLIR_DIR}"
    -DLLVM_LINK_LLVM_DYLIB=ON -DCMAKE_BUILD_TYPE=Release
    "-DCMAKE_CXX_FLAGS_RELEASE=-O0 -DNDEBUG"
  BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target CIRCTSeq
  BUILD_BYPRODUCTS ${circt_libs}
  INSTALL_COMMAND "")
ExternalProject_Get_Property(emitter_circt SOURCE_DIR BINARY_DIR)

find_package(Git REQUIRED)
set(exporter "${CMAKE_CURRENT_BINARY_DIR}/exporter")
set(source "${exporter}/lib/Conversion/Exportcpphdl/Exportcpphdl.cpp")
set(header "${exporter}/include/circt/Conversion/Exportcpphdl.h")
set(patch "${CMAKE_CURRENT_SOURCE_DIR}/../firrtl_cpphdl.patch")
add_custom_command(OUTPUT "${source}" "${header}"
  COMMAND "${CMAKE_COMMAND}" -E rm -rf "${exporter}"
  COMMAND "${GIT_EXECUTABLE}" init -q "${exporter}"
  COMMAND "${GIT_EXECUTABLE}" -C "${exporter}" apply
    --include=include/circt/Conversion/Exportcpphdl.h
    "--include=lib/Conversion/Exportcpphdl/*" "${patch}"
  DEPENDS "${patch}" VERBATIM)

# Use the same shared C++ runtime as libMLIR and libLLVM.
set(CMAKE_CXX_LINK_FLAGS "")
add_executable(firtool_emitter_support EmitterDriver.cpp "${source}" "${header}")
add_dependencies(firtool_emitter_support emitter_circt)
target_include_directories(firtool_emitter_support PRIVATE "${exporter}/include")
target_include_directories(firtool_emitter_support SYSTEM PRIVATE
  "${SOURCE_DIR}/include" "${BINARY_DIR}/include" ${MLIR_INCLUDE_DIRS})
target_compile_options(firtool_emitter_support PRIVATE -fno-rtti)
target_link_libraries(firtool_emitter_support PRIVATE ${circt_libs} MLIR LLVM)
cpphdl_strip_test_executable_properties()
add_test(NAME firtool_emitter_support COMMAND firtool_emitter_support)
set_tests_properties(firtool_emitter_support PROPERTIES TIMEOUT 180 LABELS "firtool;rtl")
