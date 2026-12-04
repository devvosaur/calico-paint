cmake_minimum_required(VERSION 4.2)

project(calico_paint LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE on)


set(GODOTCPP_API_VERSION 4.7)

add_subdirectory(third-party)

set(CALICO_PLATFORM "${CMAKE_SYSTEM_NAME}")
string(TOLOWER ${CALICO_PLATFORM} CALICO_PLATFORM)
if(GODOTCPP_TARGET STREQUAL "template_release")
    set(CALICO_TARGET release)
else()
    set(CALICO_TARGET debug)
endif()


add_subdirectory(calico_paint)