cmake_minimum_required(VERSION 3.20)
project(XiangShanFirtool LANGUAGES C CXX)

set(CMAKE_CXX_FLAGS_RELEASE "-DNDEBUG")
find_package(LLVM REQUIRED CONFIG)
find_package(MLIR REQUIRED CONFIG)
find_package(CIRCT REQUIRED CONFIG)

add_executable(firtool-cpphdl
  "${CIRCT_SOURCE_DIR}/tools/firtool/firtool.cpp"
  "${CIRCT_SOURCE_DIR}/lib/Conversion/Exportcpphdl/Exportcpphdl.cpp")
target_compile_features(firtool-cpphdl PRIVATE cxx_std_17)
target_compile_options(firtool-cpphdl PRIVATE -O2)
target_include_directories(firtool-cpphdl PRIVATE
  "${CIRCT_INCLUDE_DIRS}" "${MLIR_INCLUDE_DIRS}" "${LLVM_INCLUDE_DIRS}"
  "${CIRCT_SOURCE_DIR}/include")
target_compile_definitions(firtool-cpphdl PRIVATE ${LLVM_DEFINITIONS})
target_link_libraries(firtool-cpphdl PRIVATE
  CIRCTExportVerilog CIRCTImportFIRFile CIRCTFIRRTLTransforms CIRCTHWTransforms
  CIRCTOMTransforms CIRCTSeq CIRCTSim CIRCTSVTransforms CIRCTTransforms
  CIRCTFirtool CIRCTTargetDebugInfo MLIRBytecodeReader MLIRBytecodeWriter
  MLIRParser MLIRSupport MLIRIR MLIROptLib MLIRFuncDialect MLIRTransforms LLVMSupport)
if(LLVM_ENABLE_ZLIB)
  # The Conda linker may not find LLVM's zlib dependency in its sysroot.
  find_package(ZLIB REQUIRED)
  target_link_libraries(firtool-cpphdl PRIVATE ZLIB::ZLIB)
endif()
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(firtool-cpphdl PRIVATE -fno-rtti)
endif()
