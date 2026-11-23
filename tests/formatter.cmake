set(work "${CMAKE_CURRENT_BINARY_DIR}/formatter")
file(MAKE_DIRECTORY "${work}")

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

set(source [=[template<T> func identity(n:T)->T{return n;}
func main ( )->int32{
  // brackets inside the comment [{]
var n=identity<int32>(18);
    if(n < 19){
 var grid:int32[][]=[
 [n<<1,1],
  [2,3]
  ];
return grid[0][0]+6; // 保留原注释
 }
  return 0;
 }
]=])
set(formatted [=[template<T> func identity(n: T) -> T { return n; }
func main() -> int32 {
	// brackets inside the comment [{]
	var n = identity<int32>(18);
	if (n < 19) {
		var grid: int32[][] = [
			[n<<1, 1],
			[2, 3]
		];
		return grid[0][0] + 6; // 保留原注释
	}
	return 0;
}
]=])
file(WRITE "${work}/sample.x" "${source}")
expect_command(1 "" "formatting required" "${XF}" --check sample.x)
expect_command(0 "${formatted}" "^$" "${XF}" sample.x)
file(READ "${work}/sample.x" after_preview)
if(NOT source STREQUAL after_preview)
	message(FATAL_ERROR "Preview modified the input")
endif()
expect_command(0 "" "^$" "${XF}" --write sample.x)
expect_command(0 "" "^$" "${XF}" --check sample.x)
expect_command(0 "" "^$" "${XC}" sample.x)
expect_command(42 "" "^$" "${X}" run sample.xmod)

string(ASCII 239 187 191 bom)
set(raw "func main(){\n   var text=\"two  spaces\n unindented [text]\";  /*  note\n    preserve these spaces  */\n}\n")
file(WRITE "${work}/raw.txt.in" "${bom}${raw}")
configure_file("${work}/raw.txt.in" "${work}/crlf.x" @ONLY NEWLINE_STYLE CRLF)
expect_command(0 "" "^$" "${XF}" --write crlf.x)
expect_command(0 "" "^$" "${XF}" --check crlf.x)
file(WRITE "${work}/expected.txt.in" "${bom}func main() {\n\tvar text = \"two  spaces\n unindented [text]\"; /*  note\n    preserve these spaces  */\n}\n")
configure_file("${work}/expected.txt.in" "${work}/expected.txt" @ONLY NEWLINE_STYLE CRLF)
file(READ "${work}/expected.txt" expected_hex HEX)
file(READ "${work}/crlf.x" actual_hex HEX)
if(NOT actual_hex STREQUAL expected_hex)
	message(FATAL_ERROR "Formatter changed the BOM, line endings or token contents")
endif()
expect_command(0 "" "^$" "${XC}" --check crlf.x)

set(invalid "func main() { var text = \"unfinished; }")
file(WRITE "${work}/invalid.x" "${invalid}")
expect_command(2 "" "unterminated string literal" "${XF}" --write invalid.x)
file(READ "${work}/invalid.x" after_error)
if(NOT invalid STREQUAL after_error)
	message(FATAL_ERROR "Formatting wrote over invalid input")
endif()
