cmake_minimum_required(VERSION 3.19)
project(fooyin_cuesplitter VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(BUILD_TESTING "Build unit tests" ON)

find_package(Fooyin REQUIRED)
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Concurrent Widgets)

# Splitting logic with no fooyin dependency, so it can be unit tested on its own.
add_library(cuesplitter_core STATIC
    src/core/splitplan.cpp
    src/core/lametag.cpp
    src/core/mp3cutter.cpp
)
set_target_properties(cuesplitter_core PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
target_include_directories(cuesplitter_core PUBLIC src)
target_link_libraries(cuesplitter_core PUBLIC Qt6::Core)

create_fooyin_plugin(cuesplitter
    JSON_IN cuesplitter.json.in
    DEPENDS Fooyin::Core Fooyin::Gui Fooyin::Utils Qt6::Concurrent Qt6::Widgets cuesplitter_core
    SOURCES
        src/cuesplitterplugin.cpp
        src/cuesplitterplugin.h
        src/settings.cpp
        src/settings.h
        src/settingsdialog.cpp
        src/settingsdialog.h
        src/splitter.cpp
        src/splitter.h
)
target_include_directories(cuesplitter PRIVATE src)

# cmake --build build --target package_plugin  ->  installable .fyplugin archive
create_fooyin_plugin_bundle(cuesplitter NAME fooyin-cuesplitter FILES README.md COPYING)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_executable(cuesplitter_tests tests/tst_core.cpp)
    target_link_libraries(cuesplitter_tests PRIVATE cuesplitter_core Qt6::Test)
    add_test(NAME core COMMAND cuesplitter_tests)
endif()
