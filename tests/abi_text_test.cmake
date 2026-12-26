# ctest abi_text: the game library ABI headers' "ios-only" lines (runtime/abi_text.cmake) are no part of the other
# platforms' ABI, nor are their comments, only if, off iOS, the headers preprocess to the same code without them. Run
# with -P:
#   -DSRC=<source folder> -DWORK=<scratch folder> -DCXX=<compiler> "-DPP=<flags: preprocess to stdout, no line markers>"
#   -DINC=<include flag> [-DCASE=unbalanced|stray_end|mid_line: a mistake in the marks, which must stop the build]
cmake_minimum_required(VERSION 3.25)  # -P sets no policies: CMake 3.x would read while(TRUE) as a variable (CMP0012)
include("${SRC}/runtime/abi_text.cmake")

if(CASE)
    set(unbalanced "a\n// ios-only {\nb\n// ios-only {\nc\n// ios-only }\nd\n")  # an end mark missing
    set(stray_end "a\n// ios-only }\nb\n")
    set(mid_line "a // ios-only {\nb\n// ios-only }\nc\n")
    nx_abi_text_without_ios("${${CASE}}" got)
    message(FATAL_ERROR "accepted: ${got}")
endif()

nx_abi_text_without_ios("// ios-only {\nx\n// ios-only }\na\n// ios-only { x\nb\n// ios-only }\nc\n" got)
if(NOT got STREQUAL "a\nc\n")
    message(FATAL_ERROR "the region and its mark lines should go: got \"${got}\"")
endif()

# what counts of a text: another comment is the same text, another line of code is not
nx_abi_text_code("//" "// a\n\nint x;  // [b]; \"c\"\n#define Y 1\n  /* d */\n" got)
if(NOT got STREQUAL "int x;\n#define Y 1\n  /* d */\n")
    message(FATAL_ERROR "comments: got \"${got}\"")
endif()
nx_abi_text_code("#" "# a\r\n37b8ca0  # b; [c]\r\n\r\n%N.13 frames 59\t# d" got)
if(NOT got STREQUAL "37b8ca0\n%N.13 frames 59\n")
    message(FATAL_ERROR "a hooks list: got \"${got}\"")
endif()

file(REMOVE_RECURSE "${WORK}")
foreach(h cpu.h module.h fps.h)
    file(READ "${SRC}/runtime/include/nx/${h}" t)
    file(WRITE "${WORK}/full/nx/${h}" "${t}")
    nx_abi_text_without_ios("${t}" t)
    nx_abi_text_code("//" "${t}" t)
    file(WRITE "${WORK}/other/nx/${h}" "${t}")
endforeach()
file(WRITE "${WORK}/tu.cpp" "#include <nx/cpu.h>\n#include <nx/module.h>\n#include <nx/fps.h>\n")
separate_arguments(PP NATIVE_COMMAND "${PP}")
foreach(v full other)
    execute_process(COMMAND "${CXX}" ${PP} "${INC}${WORK}/${v}" "${WORK}/tu.cpp" OUTPUT_VARIABLE out ERROR_VARIABLE err
                    RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "preprocessing the ${v} headers failed (${rc}): ${err}")
    endif()
    string(REGEX REPLACE "[ \t\r]*\n[ \t\r\n]*" "\n" out "${out}")  # removed lines leave blank ones
    set(pp_${v} "${out}")
endforeach()
if(NOT pp_full STREQUAL pp_other)
    file(WRITE "${WORK}/full.txt" "${pp_full}")
    file(WRITE "${WORK}/other.txt" "${pp_other}")
    message(FATAL_ERROR "an \"ios-only\" region or a comment left out changes the code off iOS: compare ${WORK}/full.txt and other.txt")
endif()
string(LENGTH "${pp_full}" n)
message(STATUS "same code without the ios-only lines and the comments (${n} bytes preprocessed)")
