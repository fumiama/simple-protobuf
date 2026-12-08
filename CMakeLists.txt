cmake_minimum_required(VERSION 2.6...4.1.1)
project(simple-protobuf C)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release")
endif ()

if (CMAKE_MAJOR_VERSION LESS 3 OR (CMAKE_MAJOR_VERSION EQUAL 3 AND CMAKE_MINOR_VERSION LESS 1))
    if (CMAKE_COMPILER_IS_GNUCC OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|Intel")
        set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -std=c99")
    endif ()
else ()
    set(CMAKE_C_STANDARD 99)
    set(CMAKE_C_STANDARD_REQUIRED ON)
    set(CMAKE_C_EXTENSIONS OFF)
endif ()

include(GNUInstallDirs OPTIONAL)
if (NOT CMAKE_INSTALL_BINDIR)
    set(CMAKE_INSTALL_BINDIR "bin")
endif ()
if (NOT CMAKE_INSTALL_LIBDIR)
    set(CMAKE_INSTALL_LIBDIR "lib")
endif ()
if (NOT CMAKE_INSTALL_INCLUDEDIR)
    set(CMAKE_INSTALL_INCLUDEDIR "include")
endif ()

add_library(spb SHARED protobuf.c)
add_library(spb_static STATIC protobuf.c)
if (COMMAND target_include_directories)
    target_include_directories(spb PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    )
    target_include_directories(spb_static PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
    )
else ()
    include_directories("${CMAKE_CURRENT_SOURCE_DIR}")
endif ()
set_target_properties(spb_static PROPERTIES OUTPUT_NAME spb)
set_target_properties(spb PROPERTIES INSTALL_NAME_DIR "@rpath")

if (CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
    include(CTest)
endif ()
if (BUILD_TESTING AND CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
    add_executable(spb_basic_test tests/basic.c)
    target_link_libraries(spb_basic_test spb_static)
    add_test(NAME spb_basic COMMAND spb_basic_test)
    set_tests_properties(spb_basic PROPERTIES TIMEOUT 60)

    add_executable(spb_transaction_test tests/transaction.c)
    target_link_libraries(spb_transaction_test spb_static)
    add_test(NAME spb_transactions COMMAND spb_transaction_test)
    set_tests_properties(spb_transactions PROPERTIES TIMEOUT 60)
endif ()

install(TARGETS spb spb_static
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)
install(FILES simple_protobuf.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
