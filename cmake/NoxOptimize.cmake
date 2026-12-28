# How an optimised MSVC build (RelWithDebInfo, the msvc-release preset) is compiled and linked. CMake's own flags for
# it are a debugging build's in two ways: /Ob1 inlines only what's marked inline, and /INCREMENTAL links so that every
# call goes through a jump and what nothing uses stays in. Here the compiler inlines as /O2 does, and the link is a
# plain one: a frame takes about a tenth less of the processor's time, and the programs are half the size.
# (/OPT:NOICF: functions that come out alike keep an address each.)
# Included before the dependencies, which are built so too.
if(MSVC)
    foreach(lang C CXX)
        string(REPLACE "/Ob1" "" CMAKE_${lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${lang}_FLAGS_RELWITHDEBINFO}")
    endforeach()
    foreach(kind EXE SHARED MODULE)
        string(REGEX REPLACE "/INCREMENTAL( |$)" "/INCREMENTAL:NO /OPT:REF /OPT:NOICF\\1" CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO
               "${CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO}")
    endforeach()
endif()

# For what figures as the original game does, its thread's rounding set towards zero (noxcore/util/x87.hpp): only what's
# marked inline is inlined, as it always was. The compiler folds constants to nearest, and inlining more could have it
# fold more of them.
function(nox_exact_maths)
    if(MSVC)
        foreach(target IN LISTS ARGN)
            target_compile_options(${target} PRIVATE $<$<CONFIG:RelWithDebInfo>:/Ob1>)
        endforeach()
    endif()
endfunction()
