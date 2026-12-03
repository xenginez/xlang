add_library(xlang_module STATIC common/bytecode.cpp common/module.cpp common/module_file.cpp common/module_interface.cpp
	common/library_version.cpp common/digest.cpp common/embedded_library.cpp)
target_include_directories(xlang_module PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(xlang_module PUBLIC cxx_std_20)
target_compile_options(xlang_module PUBLIC $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(xlang_module PRIVATE ZLIB::ZLIBSTATIC)

find_package(Threads REQUIRED)
add_library(xlang_process STATIC runtime/standard_process.cpp)
target_link_libraries(xlang_process PUBLIC xlang_module PRIVATE Threads::Threads)
if(WIN32)
	target_link_libraries(xlang_process PRIVATE bcrypt)
endif()
find_package(Git QUIET)

add_library(xlang_tool_json STATIC common/tool_json.cpp)
target_compile_features(xlang_tool_json PUBLIC cxx_std_20)

add_subdirectory(x)
add_subdirectory(xc)
add_subdirectory(xb)
add_subdirectory(xd)
add_subdirectory(xf)
add_subdirectory(xl)

if(BUILD_TESTING)
	add_executable(xlang_module_test ../tests/module_roundtrip.cpp)
	target_link_libraries(xlang_module_test PRIVATE xlang_module)
	add_test(NAME xlang.module_roundtrip COMMAND xlang_module_test)
	add_executable(xlang_gc_test ../tests/compacting_gc.cpp)
	target_link_libraries(xlang_gc_test PRIVATE xlang_runtime)
	add_test(NAME xlang.compacting_gc COMMAND xlang_gc_test)
	add_test(NAME xlang.end_to_end
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DX=$<TARGET_FILE:x>
		-P ${PROJECT_SOURCE_DIR}/tests/end_to_end.cmake)
	add_test(NAME xlang.module_linking
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DXB=$<TARGET_FILE:xb> -DX=$<TARGET_FILE:x> -DHTTP=${XLANG_ENABLE_HTTP}
		-P ${PROJECT_SOURCE_DIR}/tests/module_linking.cmake)
	add_test(NAME xlang.project_build
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DXB=$<TARGET_FILE:xb> -DX=$<TARGET_FILE:x>
		"-DGIT_EXECUTABLE=${GIT_EXECUTABLE}"
		-P ${PROJECT_SOURCE_DIR}/tests/project_build.cmake)
	add_executable(xlang_process_fixture ../tests/process_fixture.c)
	add_test(NAME xlang.standard_library
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DX=$<TARGET_FILE:x> "-DLIB=${PROJECT_SOURCE_DIR}/lib"
		-DHTTP=${XLANG_ENABLE_HTTP} -DJIT=${XLANG_ENABLE_JIT} -DPROCESS_FIXTURE=$<TARGET_FILE:xlang_process_fixture>
		-P ${PROJECT_SOURCE_DIR}/tests/standard_library.cmake)
	find_program(XLANG_TEST_NODE node)
	if(XLANG_TEST_NODE)
		add_test(NAME xlang.language_server
			COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/language_server.cjs" $<TARGET_FILE:xl>)
		add_test(NAME xlang.websocket_compression
			COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/websocket_compression.cjs"
			$<TARGET_FILE:xc> $<TARGET_FILE:x>)
		set_tests_properties(xlang.websocket_compression PROPERTIES TIMEOUT 30)
	endif()
	if(XLANG_ENABLE_HTTP OR XLANG_ENABLE_TLS_SERVER OR XLANG_ENABLE_HTTP2 OR XLANG_ENABLE_HTTP3)
		find_program(XLANG_TEST_OPENSSL openssl)
	endif()
	if(XLANG_ENABLE_HTTP3 AND XLANG_TEST_OPENSSL)
		find_package(Python3 QUIET COMPONENTS Interpreter)
		if(Python3_Interpreter_FOUND)
			execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import aioquic.h3.connection"
				RESULT_VARIABLE http3_client_available OUTPUT_QUIET ERROR_QUIET)
			if(http3_client_available EQUAL 0)
				add_test(NAME xlang.http3_server
					COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/http3_server.py"
					$<TARGET_FILE:xc> $<TARGET_FILE:x> "${XLANG_TEST_OPENSSL}")
				set_tests_properties(xlang.http3_server PROPERTIES TIMEOUT 45)
			endif()
		endif()
	endif()
	if(XLANG_ENABLE_HTTP2 AND XLANG_TEST_NODE)
		add_test(NAME xlang.http2_server
			COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/http2_server.cjs"
			$<TARGET_FILE:xc> $<TARGET_FILE:x> plain)
		set_tests_properties(xlang.http2_server PROPERTIES TIMEOUT 35)
		if(XLANG_ENABLE_TLS_SERVER AND XLANG_TEST_OPENSSL)
			add_test(NAME xlang.http2_tls_server
				COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/http2_server.cjs"
				$<TARGET_FILE:xc> $<TARGET_FILE:x> tls "${XLANG_TEST_OPENSSL}")
			set_tests_properties(xlang.http2_tls_server PROPERTIES TIMEOUT 35)
		endif()
	endif()
	if(XLANG_TEST_NODE AND XLANG_TEST_OPENSSL)
		if(XLANG_ENABLE_HTTP)
			add_test(NAME xlang.tls_socket
				COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/tls_socket.cjs"
				$<TARGET_FILE:xc> $<TARGET_FILE:x> "${XLANG_TEST_OPENSSL}")
			set_tests_properties(xlang.tls_socket PROPERTIES TIMEOUT 25)
		endif()
		if(XLANG_ENABLE_TLS_SERVER)
			add_test(NAME xlang.tls_server
				COMMAND "${XLANG_TEST_NODE}" "${PROJECT_SOURCE_DIR}/tests/tls_server.cjs"
				$<TARGET_FILE:xc> $<TARGET_FILE:x> "${XLANG_TEST_OPENSSL}")
			set_tests_properties(xlang.tls_server PROPERTIES TIMEOUT 25)
		endif()
	endif()
	add_test(NAME xlang.formatter
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DXF=$<TARGET_FILE:xf> -DX=$<TARGET_FILE:x>
		-P ${PROJECT_SOURCE_DIR}/tests/formatter.cmake)
	add_test(NAME xlang.disassembly
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DXD=$<TARGET_FILE:xd>
		-P ${PROJECT_SOURCE_DIR}/tests/disassembly.cmake)
	add_test(NAME xlang.instruction_trace
		COMMAND ${CMAKE_COMMAND}
		-DXC=$<TARGET_FILE:xc> -DXD=$<TARGET_FILE:xd> -DX=$<TARGET_FILE:x>
		-P ${PROJECT_SOURCE_DIR}/tests/instruction_trace.cmake)
	if(XLANG_ENABLE_FFI)
		add_library(xlang_foreign_fixture SHARED ../tests/foreign_fixture.c)
		target_link_libraries(xlang_foreign_fixture PRIVATE Threads::Threads)
		set(debugger_fixture -DFIXTURE=$<TARGET_FILE:xlang_foreign_fixture>)
		add_test(NAME xlang.foreign_calls
			COMMAND ${CMAKE_COMMAND}
			-DXC=$<TARGET_FILE:xc> -DX=$<TARGET_FILE:x> -DFIXTURE=$<TARGET_FILE:xlang_foreign_fixture>
			-DC_HEADERS=${XLANG_ENABLE_C_HEADERS}
			-P ${PROJECT_SOURCE_DIR}/tests/foreign_calls.cmake)
		add_library(xlang_static_foreign_fixture STATIC ../tests/foreign_fixture.c)
		target_link_libraries(xlang_static_foreign_fixture PRIVATE Threads::Threads)
		target_compile_definitions(xlang_static_foreign_fixture PRIVATE XLANG_STATIC_TEST_FIXTURE)
		add_executable(xlang_static_foreign_runner x/main.cpp ../tests/static_foreign_registry.cpp)
		target_link_libraries(xlang_static_foreign_runner PRIVATE xlang_runtime CLI11::CLI11 xlang_static_foreign_fixture)
		add_test(NAME xlang.static_foreign_calls
			COMMAND ${CMAKE_COMMAND}
			-DXC=$<TARGET_FILE:xc> -DX=$<TARGET_FILE:xlang_static_foreign_runner>
			-DFIXTURE=$<TARGET_FILE:xlang_foreign_fixture> -DSTATIC_FIXTURE=ON
			-DC_HEADERS=${XLANG_ENABLE_C_HEADERS}
			-P ${PROJECT_SOURCE_DIR}/tests/foreign_calls.cmake)
	endif()
	add_test(NAME xlang.debugger
		COMMAND ${CMAKE_COMMAND} -DXC=$<TARGET_FILE:xc> -DXD=$<TARGET_FILE:xd> ${debugger_fixture}
		-P ${PROJECT_SOURCE_DIR}/tests/debugger.cmake)
	if(XLANG_ENABLE_JIT)
		add_test(NAME xlang.jit
			COMMAND ${CMAKE_COMMAND}
			-DXC=$<TARGET_FILE:xc> -DX=$<TARGET_FILE:x>
			-P ${PROJECT_SOURCE_DIR}/tests/jit.cmake)
	endif()
	if(XLANG_ENABLE_AOT)
		if(WIN32)
			set(aot_vm_suffix .obj)
		else()
			set(aot_vm_suffix .o)
		endif()
		set(aot_vm_object "${CMAKE_CURRENT_BINARY_DIR}/aot_vm_fixture${aot_vm_suffix}")
		file(GLOB aot_vm_stdlib CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/lib/*.x")
		add_custom_command(OUTPUT "${aot_vm_object}"
			COMMAND $<TARGET_FILE:xc> --aot --with-vm "${PROJECT_SOURCE_DIR}/tests/aot_vm.x" -o "${aot_vm_object}"
			DEPENDS xc "${PROJECT_SOURCE_DIR}/tests/aot_vm.x" ${aot_vm_stdlib}
			VERBATIM)
		set_source_files_properties("${aot_vm_object}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
		add_custom_target(xlang_aot_vm_object DEPENDS "${aot_vm_object}")
		add_executable(xlang_aot_vm_fixture "${aot_vm_object}")
		add_dependencies(xlang_aot_vm_fixture xlang_aot_vm_object)
		set_target_properties(xlang_aot_vm_fixture PROPERTIES LINKER_LANGUAGE CXX)
		target_link_libraries(xlang_aot_vm_fixture PRIVATE xlang_vm_aot)
		add_test(NAME xlang.aot_vm COMMAND xlang_aot_vm_fixture)
		add_executable(xlang_aot_vm_table ../tests/aot_vm_table.cpp "${aot_vm_object}")
		add_dependencies(xlang_aot_vm_table xlang_aot_vm_object)
		target_link_libraries(xlang_aot_vm_table PRIVATE xlang_module)
		add_test(NAME xlang.aot_vm_native_table COMMAND xlang_aot_vm_table)
		add_test(NAME xlang.aot
			COMMAND ${CMAKE_COMMAND}
			-DXC=$<TARGET_FILE:xc> -DXB=$<TARGET_FILE:xb> -DNATIVE_TASKS=$<TARGET_FILE:xlang_native_tasks>
			"-DGENERATOR=${CMAKE_GENERATOR}" "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}"
			"-DTOOLSET=${CMAKE_GENERATOR_TOOLSET}" -DCONFIG=$<CONFIG>
			-P ${PROJECT_SOURCE_DIR}/tests/aot.cmake)
	endif()
endif()
