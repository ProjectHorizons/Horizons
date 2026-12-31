# What of a text the game's code is made from counts for it: the text without its comments, from `mark` ("//" in a
# header, "#" in a hooks list) to the line's end, the blanks before them and the empty lines. A /* */ comment stays.
function(nx_abi_text_code mark text out)
    string(REGEX REPLACE "[ \t\r]*(${mark}[^\n]*)?\n" "\n" text "${text}\n")
    string(REGEX REPLACE "\n\n+" "\n" text "\n${text}")
    string(SUBSTRING "${text}" 1 -1 text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The text of the game library ABI headers (nx/cpu.h, ..., the top CMakeLists.txt) as the platforms other than iOS hash
# it (NX_GAME_ABI): each line from "// ios-only {" to the next "// ios-only }" left out, those lines included. A mark
# must start its line. Included by the top CMakeLists.txt, and by tests/core/abi_text_test.cmake.
function(nx_abi_text_without_ios text out)
    set(begin_mark "// ios-only {")
    set(end_mark "// ios-only }")
    set(text "\n${text}")  # every mark is then after a "\n"; taken off again at the end
    foreach(m "${begin_mark}" "${end_mark}")
        string(REPLACE "\n${m}" "" bare "${text}")
        string(FIND "${bare}" "${m}" inside)
        if(NOT inside EQUAL -1)
            message(FATAL_ERROR "nx ABI headers: \"${m}\" must start its line")
        endif()
    endforeach()
    while(TRUE)
        string(FIND "${text}" "\n${begin_mark}" b)
        if(b EQUAL -1)
            break()
        endif()
        math(EXPR b "${b} + 1")  # the region starts after the "\n"
        string(SUBSTRING "${text}" ${b} -1 rest)
        string(FIND "${rest}" "\n${end_mark}" e)
        string(FIND "${rest}" "\n${begin_mark}" next)
        # a missing end mark would leave out shared code up to the next region's end
        if(e EQUAL -1 OR (NOT next EQUAL -1 AND next LESS e))
            message(FATAL_ERROR "nx ABI headers: \"${begin_mark}\" without its \"${end_mark}\"")
        endif()
        math(EXPR e "${e} + 1")
        string(SUBSTRING "${rest}" ${e} -1 rest)
        string(FIND "${rest}" "\n" nl)  # the end mark's line goes too
        if(nl EQUAL -1)
            set(rest "")
        else()
            math(EXPR nl "${nl} + 1")
            string(SUBSTRING "${rest}" ${nl} -1 rest)
        endif()
        string(SUBSTRING "${text}" 0 ${b} head)
        set(text "${head}${rest}")
    endwhile()
    if(text MATCHES "// ios-only }")
        message(FATAL_ERROR "nx ABI headers: \"${end_mark}\" without its \"${begin_mark}\"")
    endif()
    string(SUBSTRING "${text}" 1 -1 text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()
