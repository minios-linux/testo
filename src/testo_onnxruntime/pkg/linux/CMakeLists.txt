cmake_minimum_required(VERSION 3.15)

set(CPACK_PACKAGE_NAME "testo-onnxruntime")
set(CPACK_PACKAGE_VERSION "${TESTO_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ONNX Runtime and open text models for Testo")

file(GLOB ONNX_RUNTIME_LIBRARIES "${ONNX_RUNTIME_DIR}/lib/libonnxruntime.so*")
if(NOT ONNX_RUNTIME_LIBRARIES)
    message(FATAL_ERROR "No libonnxruntime.so* found in ${ONNX_RUNTIME_DIR}/lib")
endif()

install(FILES ${ONNX_RUNTIME_LIBRARIES}
    DESTINATION /usr/lib/testo
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)

install(FILES
    ${CMAKE_SOURCE_DIR}/src/testo_nn_server/nn/TextColorPicker.onnx
    ${CMAKE_SOURCE_DIR}/src/testo_nn_server/nn/TextDetector.onnx
    ${CMAKE_SOURCE_DIR}/src/testo_nn_server/nn/TextRecognizer.onnx
    DESTINATION /usr/share/testo
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)

foreach(document LICENSE ThirdPartyNotices.txt)
    if(EXISTS "${ONNX_RUNTIME_DIR}/${document}")
        install(FILES "${ONNX_RUNTIME_DIR}/${document}"
            DESTINATION /usr/share/doc/testo-onnxruntime)
    endif()
endforeach()
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/testo.conf.in
    ${CMAKE_CURRENT_BINARY_DIR}/testo.conf @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/testo.conf
    DESTINATION /etc/ld.so.conf.d)

set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_CURRENT_SOURCE_DIR}/postinst;${CMAKE_CURRENT_SOURCE_DIR}/postrm")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6")

add_package(testo-onnxruntime-package)
