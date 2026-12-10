# Resolves the optional third-party dependencies of xlang's optional features.
#
# Each dependency is looked up on the system first (find_package / pkg-config /
# find_path + find_library). When it is missing and XLANG_FETCH_DEPENDENCIES is
# enabled, the matching upstream project is downloaded with FetchContent and
# built inside this build tree, so no manual installation is needed.
#
# OpenSSL, libffi and libclang are intentionally not fetched:
#   - OpenSSL builds with its own Perl-based Configure script and needs a
#     platform specific toolchain (NASM on Windows), which FetchContent cannot
#     drive.
#   - libffi only ships autotools build files; its Windows build additionally
#     requires an MSYS shell.
#   - libclang is part of the llvm-project submodule and is built by enabling
#     the clang project in the bundled LLVM build.
# Install those three with the platform package manager (or vcpkg) instead.

include_guard(GLOBAL)

include(FetchContent)

option(XLANG_FETCH_DEPENDENCIES
	"Download missing optional dependencies (curl, nghttp2, nghttp3) with FetchContent" ON)

set(XLANG_CURL_VERSION "curl-8_24_0" CACHE STRING
	"curl git tag used when curl is fetched")
set(XLANG_NGHTTP2_VERSION "v1.71.0" CACHE STRING
	"nghttp2 git tag used when nghttp2 is fetched")
set(XLANG_NGHTTP3_VERSION "v1.19.0" CACHE STRING
	"nghttp3 git tag used when nghttp3 is fetched")

FetchContent_Declare(xlang_curl
	GIT_REPOSITORY https://github.com/curl/curl.git
	GIT_TAG ${XLANG_CURL_VERSION}
	GIT_SHALLOW TRUE)

FetchContent_Declare(xlang_nghttp2
	GIT_REPOSITORY https://github.com/nghttp2/nghttp2.git
	GIT_TAG ${XLANG_NGHTTP2_VERSION}
	GIT_SHALLOW TRUE)

FetchContent_Declare(xlang_nghttp3
	GIT_REPOSITORY https://github.com/ngtcp2/nghttp3.git
	GIT_TAG ${XLANG_NGHTTP3_VERSION}
	GIT_SHALLOW TRUE)

function(_xlang_missing_dependency name hint)
	message(FATAL_ERROR
		"${name} was not found.\n${hint}\n"
		"Alternatively configure with -DXLANG_FETCH_DEPENDENCIES=ON to download and build it.")
endfunction()

# Adds a fetched dependency without disabling this project's own test suite.
# Some upstream projects write BUILD_TESTING into the cache, so the saved value
# is restored afterwards.
function(_xlang_make_available name)
	set(_xlang_saved_build_testing "${BUILD_TESTING}")
	set(BUILD_TESTING OFF)
	FetchContent_MakeAvailable(${name})
	if(_xlang_saved_build_testing)
		set(BUILD_TESTING ON CACHE BOOL "Enable tests" FORCE)
	else()
		set(BUILD_TESTING OFF CACHE BOOL "Enable tests" FORCE)
	endif()
	set(BUILD_TESTING "${_xlang_saved_build_testing}" PARENT_SCOPE)
endfunction()

# curl backs the HTTP/HTTPS client, the HTTP/1.1 and WebSocket servers and
# remote source imports.
function(xlang_require_curl)
	if(TARGET xlang_curl)
		return()
	endif()

	find_package(CURL 7.85 QUIET COMPONENTS HTTPS)
	if(TARGET CURL::libcurl)
		add_library(xlang_curl INTERFACE)
		target_link_libraries(xlang_curl INTERFACE CURL::libcurl)
		return()
	endif()

	if(NOT XLANG_FETCH_DEPENDENCIES)
		_xlang_missing_dependency("libcurl"
			"Install libcurl 7.85 or newer with HTTPS support (vcpkg install curl, apt install libcurl4-openssl-dev) and point CMAKE_PREFIX_PATH at it.")
	endif()

	set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
	set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
	set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
	set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
	set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
	set(CURL_ENABLE_SSL ON CACHE BOOL "" FORCE)
	set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
	set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
	set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
	set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
	set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
	if(WIN32)
		set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
		set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
	else()
		# curl must be built with a TLS backend for HTTPS and remote imports.
		find_package(OpenSSL 3.0 QUIET COMPONENTS SSL)
		if(OPENSSL_FOUND)
			set(CURL_USE_OPENSSL ON CACHE BOOL "" FORCE)
		endif()
	endif()

	_xlang_make_available(xlang_curl)

	if(NOT TARGET CURL::libcurl)
		message(FATAL_ERROR "curl was fetched from ${XLANG_CURL_VERSION} but did not define CURL::libcurl.")
	endif()
	add_library(xlang_curl INTERFACE)
	target_link_libraries(xlang_curl INTERFACE CURL::libcurl)
endfunction()

# nghttp2 backs the HTTP/2 server.
function(xlang_require_nghttp2)
	if(TARGET xlang_nghttp2)
		return()
	endif()

	find_package(nghttp2 1.61 CONFIG QUIET)
	if(TARGET nghttp2::nghttp2_static)
		add_library(xlang_nghttp2 INTERFACE)
		target_link_libraries(xlang_nghttp2 INTERFACE nghttp2::nghttp2_static)
		return()
	elseif(TARGET nghttp2::nghttp2)
		add_library(xlang_nghttp2 INTERFACE)
		target_link_libraries(xlang_nghttp2 INTERFACE nghttp2::nghttp2)
		return()
	endif()

	find_package(PkgConfig QUIET)
	if(PkgConfig_FOUND)
		pkg_check_modules(XLANG_NGHTTP2 QUIET IMPORTED_TARGET "libnghttp2>=1.61")
		if(TARGET PkgConfig::XLANG_NGHTTP2)
			add_library(xlang_nghttp2 INTERFACE)
			target_link_libraries(xlang_nghttp2 INTERFACE PkgConfig::XLANG_NGHTTP2)
			return()
		endif()
	endif()

	if(NOT XLANG_FETCH_DEPENDENCIES)
		_xlang_missing_dependency("nghttp2"
			"Install nghttp2 1.61 or newer (vcpkg install nghttp2, apt install libnghttp2-dev) and point CMAKE_PREFIX_PATH at it.")
	endif()

	set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
	set(ENABLE_LIB_ONLY ON CACHE BOOL "" FORCE)
	set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
	set(ENABLE_DOC OFF CACHE BOOL "" FORCE)
	set(ENABLE_APP OFF CACHE BOOL "" FORCE)
	set(ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(ENABLE_HPACK_TOOLS OFF CACHE BOOL "" FORCE)
	set(ENABLE_FAILMALLOC OFF CACHE BOOL "" FORCE)

	_xlang_make_available(xlang_nghttp2)

	if(TARGET nghttp2)
		add_library(xlang_nghttp2 INTERFACE)
		target_link_libraries(xlang_nghttp2 INTERFACE nghttp2)
	elseif(TARGET nghttp2_static)
		add_library(xlang_nghttp2 INTERFACE)
		target_link_libraries(xlang_nghttp2 INTERFACE nghttp2_static)
	else()
		message(FATAL_ERROR "nghttp2 was fetched from ${XLANG_NGHTTP2_VERSION} but did not define a library target.")
	endif()
endfunction()

# nghttp3 backs the HTTP/3 server together with OpenSSL 3.5 or newer (QUIC).
function(xlang_require_nghttp3)
	if(TARGET xlang_nghttp3)
		return()
	endif()

	find_package(nghttp3 1.12 CONFIG QUIET)
	if(TARGET nghttp3::nghttp3_static)
		add_library(xlang_nghttp3 INTERFACE)
		target_link_libraries(xlang_nghttp3 INTERFACE nghttp3::nghttp3_static)
		return()
	elseif(TARGET nghttp3::nghttp3)
		add_library(xlang_nghttp3 INTERFACE)
		target_link_libraries(xlang_nghttp3 INTERFACE nghttp3::nghttp3)
		return()
	endif()

	find_package(PkgConfig QUIET)
	if(PkgConfig_FOUND)
		pkg_check_modules(XLANG_NGHTTP3 QUIET IMPORTED_TARGET "libnghttp3>=1.12")
		if(TARGET PkgConfig::XLANG_NGHTTP3)
			add_library(xlang_nghttp3 INTERFACE)
			target_link_libraries(xlang_nghttp3 INTERFACE PkgConfig::XLANG_NGHTTP3)
			return()
		endif()
	endif()

	if(NOT XLANG_FETCH_DEPENDENCIES)
		_xlang_missing_dependency("nghttp3"
			"Install nghttp3 1.12 or newer (vcpkg install nghttp3, apt install libnghttp3-dev) and point CMAKE_PREFIX_PATH at it.")
	endif()

	if(CMAKE_VERSION VERSION_LESS 3.20)
		message(FATAL_ERROR "Fetching nghttp3 requires CMake 3.20 or newer; this build uses ${CMAKE_VERSION}.")
	endif()

	set(ENABLE_LIB_ONLY ON CACHE BOOL "" FORCE)
	set(ENABLE_STATIC_LIB ON CACHE BOOL "" FORCE)
	set(ENABLE_SHARED_LIB OFF CACHE BOOL "" FORCE)

	_xlang_make_available(xlang_nghttp3)

	if(TARGET nghttp3_static)
		add_library(xlang_nghttp3 INTERFACE)
		target_link_libraries(xlang_nghttp3 INTERFACE nghttp3_static)
	elseif(TARGET nghttp3)
		add_library(xlang_nghttp3 INTERFACE)
		target_link_libraries(xlang_nghttp3 INTERFACE nghttp3)
	else()
		message(FATAL_ERROR "nghttp3 was fetched from ${XLANG_NGHTTP3_VERSION} but did not define a library target.")
	endif()
endfunction()

# libffi backs calls into C dynamic libraries and C callbacks.
function(xlang_require_libffi)
	if(TARGET xlang_libffi)
		return()
	endif()

	find_path(XLANG_LIBFFI_INCLUDE_DIR ffi.h PATH_SUFFIXES ${CMAKE_LIBRARY_ARCHITECTURE})
	find_library(XLANG_LIBFFI_LIBRARY NAMES ffi libffi)
	if(NOT XLANG_LIBFFI_INCLUDE_DIR OR NOT XLANG_LIBFFI_LIBRARY)
		_xlang_missing_dependency("libffi"
			"Install libffi headers and library (vcpkg install libffi, apt install libffi-dev, brew install libffi) and point CMAKE_PREFIX_PATH at it.")
	endif()

	add_library(xlang_libffi INTERFACE)
	target_include_directories(xlang_libffi INTERFACE ${XLANG_LIBFFI_INCLUDE_DIR})
	target_link_libraries(xlang_libffi INTERFACE ${XLANG_LIBFFI_LIBRARY} ${CMAKE_DL_LIBS})
endfunction()
