cmake_minimum_required(VERSION 3.0)

add_definitions(-DTESTO_VERSION="${TESTO_VERSION}")

list(APPEND SRC_DIRS "*.cpp")

list(APPEND SRC_DIRS "backends/*.cpp")
if (WIN32)
list(APPEND SRC_DIRS "backends/hyperv/*.cpp")
endif()
if (UNIX AND NOT APPLE)
list(APPEND SRC_DIRS "backends/qemu/*.cpp")
endif()

list(APPEND SRC_DIRS "IR/*.cpp")
list(APPEND SRC_DIRS "js/*.cpp")
list(APPEND SRC_DIRS "lexer/*.cpp")
list(APPEND SRC_DIRS "main/*.cpp")
list(APPEND SRC_DIRS "parser/*.cpp")
list(APPEND SRC_DIRS "report/*.cpp")
list(APPEND SRC_DIRS "resolver/*.cpp")
list(APPEND SRC_DIRS "visitors/*.cpp")

file(GLOB SRCS ${SRC_DIRS})
list(REMOVE_ITEM SRCS ${CMAKE_CURRENT_SOURCE_DIR}/main/main.cpp)

add_library(testo_core ${SRCS})
target_link_libraries(testo_core coro pugixml stb os testo_guest_additions_protocol quickjs)

if(WIN32)
	target_link_libraries(testo_core hyperv msft virtdisk++)
endif()

if (UNIX AND NOT APPLE)
	find_package(LibArchive REQUIRED)
	target_link_libraries(testo_core qemu guestfs++ ${LibArchive_LIBRARIES})
	target_include_directories(testo_core PRIVATE ${LibArchive_INCLUDE_DIRS})
endif()

if(UNIX)
	target_link_libraries(testo_core pthread)
endif()

add_executable(testo ${CMAKE_CURRENT_SOURCE_DIR}/main/main.cpp)
target_link_libraries(testo testo_core)

file(GLOB UNIT_TESTS_SRCS "unit_tests/*.cpp")
add_executable(testo_unit_tests ${UNIT_TESTS_SRCS})
target_sources(testo_unit_tests PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/../testo_guest_additions/src/Channel.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/../testo_guest_additions/src/ExecuteContext.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/../testo_guest_additions/src/RecordingProtocol.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/../testo_guest_additions/src/ActiveWindow.cpp)
if (UNIX AND NOT APPLE)
	target_sources(testo_unit_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../testo_guest_additions/src/RecordingTransport.cpp)
endif()
target_link_libraries(testo_unit_tests testo_core)

if (UNIX AND NOT APPLE)
	# Tests use deterministic libvirt doubles, never a live VM or real stream.
	add_executable(testo_stream_buffer_tests EXCLUDE_FROM_ALL
		${CMAKE_CURRENT_SOURCE_DIR}/../../tests/guest_additions/stream_buffer_test.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/../../lib/qemu/Stream.cpp)
	add_executable(testo_ga_record_test_client EXCLUDE_FROM_ALL
		${CMAKE_CURRENT_SOURCE_DIR}/../../tests/guest_additions/record_client.cpp)
	target_link_libraries(testo_ga_record_test_client testo_core)
endif()


add_subdirectory_if_exists(pkg)
