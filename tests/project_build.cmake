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
file(TIMESTAMP "${work}/command.xmod" command_timestamp "%s")
file(TIMESTAMP "${work}/app/out/hello-app.xmod" project_timestamp "%s")
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1.1)
expect_command(0 "" "^$" "${XC}" --entry program.startup app/code/start.x -o command.xmod)
expect_command(0 "Built hello-app 0.1.0 -> ${work}/app/out/hello-app.xmod\n" "^$" "${XB}" build app/project.xproj)
file(TIMESTAMP "${work}/command.xmod" command_reused "%s")
file(TIMESTAMP "${work}/app/out/hello-app.xmod" project_reused "%s")
if(NOT command_reused STREQUAL command_timestamp OR NOT project_reused STREQUAL project_timestamp)
	message(FATAL_ERROR "A build rewrote an unchanged output")
endif()
file(WRITE "${work}/app/code/helper.x" "public func value() -> int32 { return 43; }")
expect_command(0 "" "^$" "${XC}" --entry program.startup app/code/start.x -o command.xmod)
expect_command(43 "" "^$" "${X}" run command.xmod)
expect_command(0 "Built hello-app 0.1.0 -> ${work}/app/out/hello-app.xmod\n" "^$" "${XB}" build app/project.xproj)
expect_command(43 "" "^$" "${X}" run app/out/hello-app.xmod)
file(WRITE "${work}/command.xmod" "corrupt output")
expect_command(0 "" "^$" "${XC}" --entry program.startup app/code/start.x -o command.xmod)
expect_command(43 "" "^$" "${X}" run command.xmod)
expect_command(0 "" "^$" "${XC}" --entry main app/code/start.x -o command.xmod)
expect_command(0 "" "^$" "${X}" run command.xmod)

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

foreach(name core left right app dry)
	file(MAKE_DIRECTORY "${work}/graph/${name}/src")
endforeach()
file(MAKE_DIRECTORY "${work}/graph/dist/vendor")
file(COPY "${work}/library/src/answers.xmod" DESTINATION "${work}/graph/dist/vendor")
file(WRITE "${work}/graph/core/core.xproj" [=[
[project]
name = "core"
version = "1.2.3"
[build]
type = "library"
output = "../dist/libs/core.xmod"
]=])
file(WRITE "${work}/graph/core/src/lib.x" [=[
public class Item {
	public var value: int32;
	construct(n: int32) { this.value = n; }
}
var count = 19;
public func next() -> Item { count += 1; return new Item(count); }
public template<T> func keep(value: T) -> T { return value; }
]=])
foreach(name left right)
	file(WRITE "${work}/graph/${name}/project.xproj"
		"[project]\nname='${name}'\n[build]\ntype='library'\noutput='../dist/libs/${name}.xmod'\n[dependencies]\nclock={path='../core/core.xproj', version='>=1.2.0,<2.0.0'}\n")
	file(WRITE "${work}/graph/${name}/src/lib.x" [=[
import "clock", type=package as core;
public using Item = core.Item;
public func next() -> Item { return core.next(); }
public template<T> func keep(value: T) -> T { return core.keep(value); }
]=])
endforeach()
file(WRITE "${work}/graph/app/app.xproj" [=[
[project]
name = "graph"
[build]
output = "../dist/app.xmod"
[dependencies]
left = { path = "../left/project.xproj" }
right = { path = "../right/project.xproj" }
vendor = { path = "../dist/vendor/answers.xmod" }
]=])
file(WRITE "${work}/graph/app/src/main.x" [=[
import "left", type=package as left;
import "right", type=package as right;
import "vendor", type=package as vendor;
func main() -> int32 {
	var a: left.Item = left.next();
	var b: left.Item = right.next();
	return left.keep(a.value + b.value + vendor.answer() - 41);
}
]=])
expect_command(0 "Built graph -> ${work}/graph/dist/app.xmod\n" "^$" "${XB}" build graph/app/app.xproj)
file(COPY "${work}/graph/dist/" DESTINATION "${work}/graph/deploy")
expect_command(42 "" "^$" "${X}" run graph/deploy/app.xmod)
expect_command(1 "" "package 'left' is not a declared project dependency" "${XC}" --check graph/app/src/main.x)
foreach(module IN ITEMS libs/core libs/left libs/right app)
	file(TIMESTAMP "${work}/graph/dist/${module}.xmod" original_${module} "%s")
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1.1)
expect_command(0 "Built graph -> ${work}/graph/dist/app.xmod\n" "^$" "${XB}" build graph/app/app.xproj)
foreach(module IN ITEMS libs/core libs/left libs/right app)
	file(TIMESTAMP "${work}/graph/dist/${module}.xmod" reused "%s")
	if(NOT reused STREQUAL original_${module})
		message(FATAL_ERROR "An unchanged dependency was written again: ${module}")
	endif()
endforeach()
file(WRITE "${work}/graph/right/src/lib.x" [=[
import "clock", type=package as core;
public using Item = core.Item;
public func next() -> Item { return new core.Item(core.next().value + 1); }
]=])
expect_command(0 "Built graph -> ${work}/graph/dist/app.xmod\n" "^$" "${XB}" build graph/app/app.xproj)
expect_command(43 "" "^$" "${X}" run graph/dist/app.xmod)
foreach(module IN ITEMS libs/core libs/left libs/right app)
	file(TIMESTAMP "${work}/graph/dist/${module}.xmod" updated "%s")
	if(module STREQUAL "libs/right" OR module STREQUAL "app")
		if(updated STREQUAL original_${module})
			message(FATAL_ERROR "A changed dependency or its consumer was reused: ${module}")
		endif()
	elseif(NOT updated STREQUAL original_${module})
		message(FATAL_ERROR "An unrelated dependency was rebuilt: ${module}")
	endif()
endforeach()

file(WRITE "${work}/graph/core/dry.xproj"
	"[project]\nname='dry-core'\n[build]\ntype='library'\noutput='../dry-output/core.xmod'\n")
file(WRITE "${work}/graph/dry/src/main.x" [=[
import "core", type=package as core;
func main() -> int32 { return core.next().value; }
]=])
file(WRITE "${work}/graph/dry/app.xproj"
	"[project]\nname='dry-app'\n[build]\noutput='../dry-output/app.xmod'\n[dependencies]\ncore={path='../core/dry.xproj'}\n")
expect_command(0 "" "^$" "${XB}" check graph/dry/app.xproj)
file(WRITE "${work}/graph/dry/prebuilt-version.xproj"
	"[project]\nname='prebuilt-version'\n[dependencies]\ncore={path='../dist/libs/core.xmod', version='>=1.2.0,<2.0.0'}\n")
expect_command(0 "" "^$" "${XB}" check graph/dry/prebuilt-version.xproj)
if(EXISTS "${work}/graph/dry-output")
	message(FATAL_ERROR "xb check wrote project dependencies or the root artifact")
endif()
file(WRITE "${work}/graph/dry/bad-version.xproj"
	"[project]\nname='bad-version'\n[dependencies]\ncore={path='../core/core.xproj', version='2.0.0'}\n")
expect_command(1 "" "requires version '2.0.0', found '1.2.3'" "${XB}" check graph/dry/bad-version.xproj)
file(WRITE "${work}/graph/dry/duplicate.xproj"
	"[project]\nname='duplicate'\n[build]\noutput='../dist/libs/core.xmod'\n[dependencies]\ncore={path='../core/core.xproj'}\n")
expect_command(1 "" "multiple projects write the same output" "${XB}" check graph/dry/duplicate.xproj)
file(WRITE "${work}/graph/dry/cycle.xproj"
	"[project]\nname='cycle'\n[build]\ntype='library'\n[dependencies]\ncore={path='../core/cycle.xproj'}\n")
file(WRITE "${work}/graph/core/cycle.xproj"
	"[project]\nname='cycle-core'\n[build]\ntype='library'\n[dependencies]\nother={path='../dry/cycle.xproj'}\n")
expect_command(1 "" "cyclic project dependency" "${XB}" check graph/dry/cycle.xproj)

file(WRITE "${work}/graph/dist/libs/wrapper.x" [=[
import "../vendor/answers.xmod", type=module as vendor;
public func result() -> int32 { return vendor.answer(); }
]=])
expect_command(0 "" "^$" "${XC}" --library graph/dist/libs/wrapper.x)
file(WRITE "${work}/graph/dry/src/lock.x" [=[
import "wrapper", type=package as library;
func main() -> int32 { return library.result(); }
]=])
file(WRITE "${work}/graph/dry/lock.xproj"
	"[project]\nname='lock-app'\nroot='lock.x'\n[dependencies]\nwrapper={path='../dist/libs/wrapper.xmod'}\n")
file(REMOVE "${work}/graph/dry/lock.xlock")
expect_command(1 "" "dependency lock file is missing" "${XB}" check --locked graph/dry/lock.xproj)
expect_command(0 "Built lock-app -> ${work}/graph/dry/build/lock-app.xmod\n" "^$" "${XB}" build --write-lock graph/dry/lock.xproj)
file(READ "${work}/graph/dry/lock.xlock" first_lock)
foreach(locked_file IN ITEMS "libs/wrapper.xmod" "vendor/answers.xmod")
	if(NOT first_lock MATCHES "file ../dist/${locked_file}")
		message(FATAL_ERROR "Lock omits the binary dependency ${locked_file}")
	endif()
endforeach()
expect_command(0 "" "^$" "${XB}" check --locked graph/dry/lock.xproj)
expect_command(0 "Built lock-app -> ${work}/graph/dry/build/lock-app.xmod\n" "^$" "${XB}" build --write-lock graph/dry/lock.xproj)
file(READ "${work}/graph/dry/lock.xlock" second_lock)
if(NOT first_lock STREQUAL second_lock)
	message(FATAL_ERROR "Writing the same dependency lock changed it")
endif()
file(SHA256 "${work}/graph/dry/build/lock-app.xmod" original_binary)
file(APPEND "${work}/graph/dist/vendor/answers.xmod" "changed")
expect_command(1 "" "dependency changed since it was locked: file ../dist/vendor/answers.xmod"
	"${XB}" build --locked graph/dry/lock.xproj)
file(COPY "${work}/library/src/answers.xmod" DESTINATION "${work}/graph/dist/vendor")
file(SHA256 "${work}/graph/dry/build/lock-app.xmod" final_binary)
if(NOT original_binary STREQUAL final_binary)
	message(FATAL_ERROR "A failed locked build changed the application")
endif()

if(GIT_EXECUTABLE AND EXISTS "${GIT_EXECUTABLE}")
	# The local fixture supplies its own Git configuration.
	set(ENV{GIT_CONFIG_COUNT} "0")
	set(repository "${work}/git-library")
	file(MAKE_DIRECTORY "${repository}/src" "${work}/git-app/src")
	file(WRITE "${repository}/src/lib.x" "public func value() -> int32 { return 42; }")
	file(WRITE "${repository}/xlang.xproj" [=[
[project]
name = "git-library"
version = "1.2.3"
[build]
type = "library"
]=])
	file(WRITE "${repository}/escape.xproj" [=[
[project]
name = "git-library"
version = "1.2.3"
[build]
type = "library"
output = "../escape.xmod"
]=])
	function(fixture_git)
		execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${repository}" ${ARGN}
			RESULT_VARIABLE code OUTPUT_QUIET ERROR_VARIABLE error TIMEOUT 10)
		if(NOT code STREQUAL "0")
			message(FATAL_ERROR "Git fixture failed: ${ARGN}: ${error}")
		endif()
	endfunction()
	fixture_git(init --quiet)
	fixture_git(add -- xlang.xproj escape.xproj src/lib.x)
	fixture_git(-c user.name=Fixture -c user.email=fixture@localhost -c commit.gpgsign=false
		commit --quiet --allow-empty -m fixture)
	fixture_git(tag -f xlang-1.2.3)
	execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${repository}" rev-parse HEAD
		RESULT_VARIABLE resolved OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE)
	if(NOT resolved STREQUAL "0")
		message(FATAL_ERROR "Could not resolve the Git fixture commit")
	endif()
	set(initial_revision "${revision}")
	if(WIN32)
		set(git_url "file:///${repository}")
	else()
		set(git_url "file://${repository}")
	endif()
	file(WRITE "${work}/git-app/src/main.x" "import \"math\", type=package as math; func main() -> int32 { return math.value(); }")
	set(git_manifest [=[
[project]
name = "git-app"
[build]
output = "out/git-app.xmod"
[dependencies]
math = { git = "@git_url@", tag = "xlang-1.2.3", rev = "@revision@", manifest = "@selected@", version = ">=1.2.0,<2.0.0" }
]=])
	set(selected xlang.xproj)
	string(CONFIGURE "${git_manifest}" document @ONLY)
	file(WRITE "${work}/git-app/xlang.xproj" "${document}")
	expect_command(0 "" "^$" "${XB}" check git-app/xlang.xproj)
	expect_command(0 "Built git-app -> ${work}/git-app/out/git-app.xmod\n" "^$" "${XB}" build git-app/xlang.xproj)
	expect_command(42 "" "^$" "${X}" run git-app/out/git-app.xmod)
	set(selected escape.xproj)
	string(CONFIGURE "${git_manifest}" document @ONLY)
	file(WRITE "${work}/git-app/escape.xproj" "${document}")
	expect_command(1 "" "Git dependency path escapes its checkout" "${XB}" check git-app/escape.xproj)
	set(selected xlang.xproj)
	string(LENGTH "${revision}" revision_length)
	string(REPEAT "0" "${revision_length}" revision)
	string(CONFIGURE "${git_manifest}" document @ONLY)
	file(WRITE "${work}/git-app/wrong-revision.xproj" "${document}")
	expect_command(1 "" "Git dependency revision mismatch" "${XB}" check git-app/wrong-revision.xproj)

	string(REPLACE [=[, rev = "@revision@"]=] "" git_tag_manifest "${git_manifest}")
	string(CONFIGURE "${git_tag_manifest}" tag_document @ONLY)
	file(WRITE "${work}/git-app/tag.xproj" "${tag_document}")
	expect_command(0 "Built git-app -> ${work}/git-app/out/git-app.xmod\n" "^$" "${XB}" build --write-lock git-app/tag.xproj)
	file(WRITE "${repository}/src/lib.x" "public func value() -> int32 { return 99; }")
	fixture_git(add -- src/lib.x)
	fixture_git(-c user.name=Fixture -c user.email=fixture@localhost -c commit.gpgsign=false commit --quiet -m moved)
	fixture_git(tag -f xlang-1.2.3)
	string(SUBSTRING "${initial_revision}" 0 10 short_revision)
	set(pinned_dir "pinned-${short_revision}")
	string(REPLACE "out/git-app.xmod" "${pinned_dir}/git-app.xmod" pinned_document "${tag_document}")
	file(WRITE "${work}/git-app/tag.xproj" "${pinned_document}")
	expect_command(0 "Built git-app -> ${work}/git-app/${pinned_dir}/git-app.xmod\n" "^$" "${XB}" build --locked git-app/tag.xproj)
	expect_command(42 "" "^$" "${X}" run git-app/${pinned_dir}/git-app.xmod)

	foreach(tag IN ITEMS v1.2.3 v1.12.0 v1.13.0 v2.0.0)
		fixture_git(update-ref -d "refs/tags/${tag}")
	endforeach()
	fixture_git(tag v1.2.3)
	function(publish_fixture_version version value)
		file(WRITE "${repository}/src/lib.x" "public func value() -> int32 { return ${value}; }")
		file(WRITE "${repository}/xlang.xproj"
			"[project]\nname='git-library'\nversion='${version}'\n[build]\ntype='library'\n")
		fixture_git(add -- src/lib.x xlang.xproj)
		fixture_git(-c user.name=Fixture -c user.email=fixture@localhost -c commit.gpgsign=false
			commit --quiet -m "${version}")
		fixture_git(-c user.name=Fixture -c user.email=fixture@localhost -c tag.gpgSign=false
			tag -a "v${version}" -m "${version}")
	endfunction()
	publish_fixture_version("1.12.0" 42)
	fixture_git(tag v2.0.0)
	set(auto_manifest "
[project]
name = 'git-auto'
[build]
output = 'auto/git-auto.xmod'
[dependencies]
math = { git = '${git_url}', version = '>=1.2.0,<2.0.0' }
")
	file(WRITE "${work}/git-app/auto.xproj" "${auto_manifest}")
	expect_command(0 "Built git-auto -> ${work}/git-app/auto/git-auto.xmod\n" "^$" "${XB}" build --write-lock git-app/auto.xproj)
	expect_command(42 "" "^$" "${X}" run git-app/auto/git-auto.xmod)
	publish_fixture_version("1.13.0" 99)
	expect_command(0 "Built git-auto -> ${work}/git-app/auto/git-auto.xmod\n" "^$" "${XB}" build git-app/auto.xproj)
	expect_command(99 "" "^$" "${X}" run git-app/auto/git-auto.xmod)
	expect_command(0 "Built git-auto -> ${work}/git-app/auto/git-auto.xmod\n" "^$" "${XB}" build --locked git-app/auto.xproj)
	expect_command(42 "" "^$" "${X}" run git-app/auto/git-auto.xmod)
	string(REPLACE ">=1.2.0,<2.0.0" ">=3.0.0" missing_version "${auto_manifest}")
	file(WRITE "${work}/git-app/auto-missing.xproj" "${missing_version}")
	expect_command(1 "" "no Git semantic version tag matches" "${XB}" check git-app/auto-missing.xproj)
endif()
