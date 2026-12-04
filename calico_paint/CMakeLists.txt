cmake_minimum_required(VERSION 4.2)

add_library(calico_paint SHARED)

target_include_directories(calico_paint 
    PUBLIC 
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# ---- MSVC hack: unset default config for exceptions ----
if (MSVC)
    string(REGEX REPLACE "/EH[a-z\-]*" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
endif()

# ---- COMPILE FLAGS ----
# disable RTTI and exceptions
target_compile_options(calico_paint 
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>: /GR- /EHs- /EHc- /wd4530 > # wd4530 ignore exception handling warning
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>: -fno-rtti -fno-exceptions >
    PUBLIC
         $<$<CXX_COMPILER_ID:MSVC>: /Zc:preprocessor >
)

file(GLOB_RECURSE ALL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE ALL_PRIVATE_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
file(GLOB_RECURSE ALL_PUBLIC_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
target_sources(calico_paint
    PRIVATE
        ${ALL_SOURCES}
    PRIVATE FILE_SET private_headers TYPE HEADERS FILES ${ALL_PRIVATE_HEADERS}
    PUBLIC FILE_SET headers TYPE HEADERS FILES ${ALL_PUBLIC_HEADERS} 
)

target_link_libraries(calico_paint
    PRIVATE godot-cpp

)

set(CALICO_ADDON_BIN "${PROJECT_SOURCE_DIR}/project/addons/calico_paint/bin")

target_compile_definitions(calico_paint
    PRIVATE SHADER_DIR="res://addons/calico_paint/shaders"
)

set_target_properties(calico_paint PROPERTIES
    PREFIX lib
    OUTPUT_NAME "calico-paint.${CALICO_PLATFORM}.${CALICO_TARGET}"
    # $<1:${}> : do not add release/debug folder
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CALICO_ADDON_BIN}>"   # .dll (Windows)
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CALICO_ADDON_BIN}>"   # .so / .dylib
)