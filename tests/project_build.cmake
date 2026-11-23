set(work "${CMAKE_CURRENT_BINARY_DIR}/project_build")
file(MAKE_DIRECTORY "${work}/app/code" "${work}/library/src")

function(expect_command expected_code expected_output expected_error)
	execute_process(
		COMMAND ${ARGN}
		WORKING_DIRECTORY "${work}"
		RESULT_VARIABLE code
		OUTPUT_VARIABLE output
		ERROR_VARIABLE error
		ENCODING UTF-8
		TIMEOUT 10
	)
	if(NOT code STREQUAL expected_code OR NOT output STREQUAL expected_output OR NOT error MATCHES "${expected_error}")
		message(FATAL_ERROR "Command failed: ${ARGN}\nExit: ${code}\nOutput: ${output}\nError: ${error}")
	endif()
endfunction()

file(WRITE "${work}/app/code/helper.x" "public func value() -> int32 { return 42; }")
file(WRITE "${work}/app/code/start.x" [=[
import "./helper.x" as helper;
func main() -> int32 { return 0; }
namespace program { func startup() -> int32 { return helper.value(); } }
]=])

file(WRITE "${work}/app/project.xproj" [=[
[project]
name = "hello-app"
version = "0.1.0"
sources = "code"
root = "start.x"
entry = "program.startup"

[build]
type = "module"
output = "out/hello-app.xmod"
]=])
expect_command(0 "" "^$" "${XB}" check app/project.xproj)
expect_command(0 "Built hello-app 0.1.0 -> ${work}/app/out/hello-app.xmod\n" "^$" "${XB}" build app/project.xproj)
expect_command(42 "" "^$" "${X}" run app/out/hello-app.xmod)
expect_command(0 "" "^$" "${XC}" --entry program.startup app/code/start.x -o command.xmod)
expect_command(42 "" "^$" "${X}" run command.xmod)

file(WRITE "${work}/library/src/lib.x" "public func answer() -> int32 { return 42; }")
file(WRITE "${work}/library/project.xproj" "[project]\nname = 'answers'\n[build]\ntype = 'library'\noutput = 'src/answers.xmod'\n")
expect_command(0 "Built answers -> ${work}/library/src/answers.xmod\n" "^$" "${XB}" build library/project.xproj)
expect_command(1 "" "library module has no executable entry function" "${X}" run library/src/answers.xmod)
file(WRITE "${work}/use_library.x" [=[
import "./library/src/answers.xmod", type=module as lib;
func main() -> int32 { return lib.answer(); }
]=])
expect_command(0 "" "^$" "${XC}" use_library.x)
expect_command(42 "" "^$" "${X}" run use_library.xmod)

file(WRITE "${work}/xlang.xproj" "[project]\nname = 'checked-only'\nsources = 'app/code'\nroot = 'start.x'\n")
expect_command(0 "" "^$" "${XB}" check)
if(EXISTS "${work}/build/checked-only.xmod")
	message(FATAL_ERROR "xb check created a module")
endif()

file(WRITE "${work}/app/missing_entry.xproj" "[project]\nname = 'no-entry'\nsources = 'code'\nroot = 'start.x'\nentry = 'program.missing'\n")
expect_command(1 "" "missing entry function 'program.missing'" "${XB}" build app/missing_entry.xproj)
file(WRITE "${work}/app/invalid.xproj" "[project]\nname = 'bad'\nunknown = true\n")
expect_command(1 "" "unsupported project setting 'project.unknown'" "${XB}" check app/invalid.xproj)
file(WRITE "${work}/app/bad_toml.xproj" "[project\nname = 'bad'\n")
expect_command(1 "" "bad_toml.xproj" "${XB}" build app/bad_toml.xproj)
