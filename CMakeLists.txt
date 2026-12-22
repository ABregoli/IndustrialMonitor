cmake_minimum_required(VERSION 3.25)
project(IndustrialMonitor VERSION 1.2.0 DESCRIPTION "Industrial Production Monitoring System" LANGUAGES C CXX)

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

add_executable(IndustrialMonitor WIN32 main.cpp resources/app.rc)
target_link_libraries(IndustrialMonitor PRIVATE im::dashboard)
target_compile_definitions(IndustrialMonitor PRIVATE IM_VERSION="${PROJECT_VERSION}")
target_compile_options(IndustrialMonitor PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive->)
target_link_options(IndustrialMonitor PRIVATE /ENTRY:mainCRTStartup)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT IndustrialMonitor)

add_executable(IndustrialMonitorServer server.cpp resources/app.rc)
target_link_libraries(IndustrialMonitorServer PRIVATE im::network)
target_compile_options(IndustrialMonitorServer PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive->)

# Configurazione e temi accanto all'eseguibile. I file di configurazione gia'
# presenti non vengono sovrascritti: contengono le modifiche dell'utente.
add_custom_command(TARGET IndustrialMonitor POST_BUILD
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DTARGET=$<TARGET_FILE_DIR:IndustrialMonitor> -P ${CMAKE_SOURCE_DIR}/cmake/CopyRuntimeFiles.cmake
  VERBATIM)

im_copy_dlls(IndustrialMonitor)
im_copy_dlls(IndustrialMonitorServer)
install(TARGETS IndustrialMonitor IndustrialMonitorServer snap7 RUNTIME DESTINATION . COMPONENT app)
install(FILES "${snap7_SOURCE_DIR}/lgpl-3.0.txt" "${snap7_SOURCE_DIR}/gpl.txt" DESTINATION licenses/snap7 COMPONENT app)
install(DIRECTORY config DESTINATION . COMPONENT app)
install(DIRECTORY resources/themes DESTINATION resources COMPONENT app)
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME IndustrialMonitor)
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};IndustrialMonitor;app;/")
set(CPACK_ARCHIVE_COMPONENT_INSTALL OFF)
include(CPack)

add_custom_target(installer
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DBINARY=${CMAKE_BINARY_DIR} -DVERSION=${PROJECT_VERSION} -P ${CMAKE_SOURCE_DIR}/cmake/BuildInstaller.cmake
  VERBATIM)
add_dependencies(installer IndustrialMonitor IndustrialMonitorServer)

if(IM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
