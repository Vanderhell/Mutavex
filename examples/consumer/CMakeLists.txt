cmake_minimum_required(VERSION 3.20)
project(mutavex_installed_consumer LANGUAGES C)

include(CTest)
find_package(Mutavex 0.1.0 CONFIG REQUIRED)

add_executable(mutavex_installed_consumer ../minimal.c)
target_link_libraries(mutavex_installed_consumer PRIVATE Mutavex::mutavex)
add_test(NAME mutavex_installed_consumer COMMAND mutavex_installed_consumer)
