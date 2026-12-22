cmake_minimum_required(VERSION 3.25)
project(IndustrialMonitor VERSION 1.0.0 DESCRIPTION "Industrial Production Monitoring System" LANGUAGES C CXX)

option(IM_BUILD_TESTS "Compila i test GoogleTest" ON)

if(NOT WIN32)
  message(FATAL_ERROR "IndustrialMonitor supporta Windows 10/11.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Runtime statico: l'eseguibile non richiede il Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(Dependencies)
include(EmbedMigrations)
include(Modules)

if(IM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
