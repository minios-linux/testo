cmake_minimum_required(VERSION 3.0)

set(CPACK_PACKAGE_NAME "testo")
set(CPACK_PACKAGE_VERSION "${TESTO_VERSION}")

install(PROGRAMS
	${CMAKE_CURRENT_SOURCE_DIR}/usr/bin/testo
	DESTINATION /usr/bin
	PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

install(TARGETS testo
	DESTINATION /usr/libexec
	PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST
	/usr
	/usr/bin
)

set(CPACK_RPM_PRE_INSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/preinst)
set(CPACK_RPM_POST_INSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/postinst)
set(CPACK_RPM_POST_UNINSTALL_SCRIPT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/postrm)

set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${CMAKE_CURRENT_SOURCE_DIR}/preinst;${CMAKE_CURRENT_SOURCE_DIR}/postinst;${CMAKE_CURRENT_SOURCE_DIR}/postrm")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

set(CPACK_DEBIAN_PACKAGE_DEPENDS "\
	libvirt0 (>= 3.0.0), \
	libvirt-clients (>= 3.0.0), \
	libvirt-daemon-system (>= 3.0.0), \
	qemu-system-x86 (>= 2.8) | qemu-system (>= 2.8), \
	dnsmasq-base, \
	ffmpeg, \
	libguestfs0 (>= 1.34.6), \
	libarchive13t64 | libarchive13 \
")

set(CPACK_RPM_PACKAGE_REQUIRES "\
	libvirt >= 3.0.0 \
	qemu-kvm \
	dnsmasq \
	ffmpeg \
	libguestfs >= 1.38.4 \
	libarchive \
")

add_package(testo-package)
add_dependencies(testo-package testo)
