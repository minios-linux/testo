cmake_minimum_required(VERSION 3.0)

add_definitions(-DTESTO_VERSION="${TESTO_VERSION}")

if (ONNX_RUNTIME_DIR)
	if (EXISTS "${ONNX_RUNTIME_DIR}/include/onnxruntime_cxx_api.h")
		include_directories(${ONNX_RUNTIME_DIR}/include)
	elseif (EXISTS "${ONNX_RUNTIME_DIR}/include/onnxruntime/core/session/onnxruntime_cxx_api.h")
		include_directories(${ONNX_RUNTIME_DIR}/include/onnxruntime/core/session/)
	else()
		message(FATAL_ERROR "ONNX_RUNTIME_DIR does not contain ONNX Runtime C/C++ headers")
	endif()
	link_directories(${ONNX_RUNTIME_DIR}/lib/)
else()
	find_package(onnxruntime CONFIG REQUIRED)
endif()

if (USE_CUDA)
	find_package(CUDAToolkit)
	include_directories(${CUDAToolkit_INCLUDE_DIRS})
	add_definitions(-DUSE_CUDA=1)
	include_directories(${ONNX_RUNTIME_DIR}/include/onnxruntime/core/providers/cuda/)
endif()

file(GLOB SRCS *.cpp)

if (UNIX)
	list(REMOVE_ITEM SRCS ${CMAKE_CURRENT_SOURCE_DIR}/MainWin.cpp)
endif()
if (WIN32)
	list(REMOVE_ITEM SRCS ${CMAKE_CURRENT_SOURCE_DIR}/MainLinux.cpp)
endif()

add_executable(testo_nn_server ${SRCS})

target_link_libraries(testo_nn_server coro stb js nn version_number)

if (USE_CUDA)
	target_link_libraries(testo_nn_server CUDA::cudart_static)
endif()

if (UNIX)
	target_link_libraries(testo_nn_server pthread)
endif()

add_subdirectory(js)
add_subdirectory(nn)
add_subdirectory(pkg)

if (UNIX AND NOT APPLE)
	add_executable(testo_recorder_nn_fixture EXCLUDE_FROM_ALL
		../../tests/recorder/nn_server.cpp MessageHandler.cpp Exceptions.cpp)
	target_link_libraries(testo_recorder_nn_fixture coro stb js nn version_number pthread)
	if (USE_CUDA)
		target_link_libraries(testo_recorder_nn_fixture CUDA::cudart_static)
	endif()
endif()
