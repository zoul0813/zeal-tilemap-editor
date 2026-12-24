# The aperture may hide any code at 0x8000-0xbfff. Screen is linked first;
# its aperture routines and their private helpers precede screen_exit.
file(READ "${MAP}" symbols)
foreach(symbol IN ITEMS s__TEXT _screen_exit)
    string(REGEX MATCH "[\n\r] +([0-9A-F]+) +${symbol} +" entry "${symbols}")
    if(NOT entry OR 0x${CMAKE_MATCH_1} LESS 0x4000 OR NOT 0x${CMAKE_MATCH_1} LESS 0x8000)
        message(FATAL_ERROR "${symbol} must be in user page 1 (0x4000-0x7fff)")
    endif()
endforeach()
