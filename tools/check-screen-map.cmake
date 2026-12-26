# The aperture may hide any code at 0x8000-0xbfff. Screen is linked first;
# its aperture routines and their private helpers precede screen_exit.
file(READ "${MAP}" symbols)
foreach(symbol IN ITEMS s__TEXT _screen_exit)
    string(REGEX MATCH "[\n\r] +([0-9A-F]+) +${symbol} +" entry "${symbols}")
    if(NOT entry OR 0x${CMAKE_MATCH_1} LESS 0x4000 OR NOT 0x${CMAKE_MATCH_1} LESS 0x8000)
        message(FATAL_ERROR "${symbol} must be in user page 1 (0x4000-0x7fff)")
    endif()
endforeach()

# ZealOS file I/O buffers must remain wholly within one user page.
string(REGEX MATCH "[\n\r] +([0-9A-F]+) +_work_pixels +" entry "${symbols}")
if(NOT entry)
    message(FATAL_ERROR "Missing file I/O buffer")
endif()
math(EXPR work_offset "0x${CMAKE_MATCH_1} & 0x3fff")
if(work_offset GREATER 15872)
    message(FATAL_ERROR "File I/O buffer crosses a user page boundary")
endif()

# Reserve room for the native 256-byte canary and stack below the OS boundary.
string(REGEX MATCH "[\n\r] +([0-9A-F]+) +s__HEAP +" entry "${symbols}")
if(NOT entry OR 0x${CMAKE_MATCH_1} GREATER 0xfe00)
    message(FATAL_ERROR "Tilemap editor leaves insufficient user stack space")
endif()
