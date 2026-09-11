cmake_minimum_required(VERSION 3.15)

if(NOT ONNX_RUNTIME_DIR)
    message(FATAL_ERROR "ONNX_RUNTIME_DIR is required to package testo-onnxruntime")
endif()

add_subdirectory(pkg/linux)
