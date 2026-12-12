cmake_minimum_required(VERSION 3.20)
project(ScreenResy LANGUAGES C RC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Link the C runtime into the exe, so it runs on any PC with nothing else to install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(ScreenResy
    src/main.c
    src/commandline.c
    src/display.c
    src/window.c
    src/ScreenResy.rc
)

target_compile_definitions(ScreenResy PRIVATE UNICODE _UNICODE)
target_link_libraries(ScreenResy PRIVATE user32 gdi32 shell32 comctl32)

if(MSVC)
    target_compile_options(ScreenResy PRIVATE
        /W4 /WX
        $<$<NOT:$<CONFIG:Debug>>:/Gw /Gy /GL>
    )
    # src/ScreenResy.rc embeds src/app.manifest; the linker must not add a manifest of its own.
    target_link_options(ScreenResy PRIVATE
        /MANIFEST:NO
        $<$<NOT:$<CONFIG:Debug>>:/OPT:REF /OPT:ICF /LTCG>
    )
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(ScreenResyTests
        tests/test_screenresy.c
        src/commandline.c
        src/display.c
        src/window.c
        src/ScreenResy.rc
    )
    target_include_directories(ScreenResyTests PRIVATE src tests)
    target_compile_definitions(ScreenResyTests PRIVATE UNICODE _UNICODE)
    target_link_libraries(ScreenResyTests PRIVATE user32 gdi32 shell32 comctl32)
    # Redirect Windows display calls in every test translation unit. The tests
    # use hidden dialogs and never read or change the computer's display modes.
    if(MSVC)
        target_compile_options(ScreenResyTests PRIVATE /W4 /WX $<$<COMPILE_LANGUAGE:C>:/FIfake_windows.h>)
        target_link_options(ScreenResyTests PRIVATE /MANIFEST:NO)
    else()
        target_compile_options(ScreenResyTests PRIVATE $<$<COMPILE_LANGUAGE:C>:-includefake_windows.h>)
    endif()
    add_test(NAME ScreenResyTests COMMAND ScreenResyTests)
endif()
