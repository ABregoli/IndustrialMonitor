# Dipendenze esterne, tutte a versione fissata per build riproducibili.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# --- FLTK (GUI) -------------------------------------------------------------
set(FLTK_BUILD_TEST OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_FLUID OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_FLTK_OPTIONS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_FORMS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_GL OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_HTML_DOCS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_PDF_DOCS OFF CACHE BOOL "" FORCE)
set(FLTK_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FLTK_MSVC_RUNTIME_DLL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(fltk
  GIT_REPOSITORY https://github.com/fltk/fltk.git
  GIT_TAG release-1.4.5
  GIT_SHALLOW TRUE
  SYSTEM)

# --- spdlog (logging) -------------------------------------------------------
FetchContent_Declare(spdlog
  GIT_REPOSITORY https://github.com/gabime/spdlog.git
  GIT_TAG v1.17.0
  GIT_SHALLOW TRUE
  SYSTEM)

# --- nlohmann/json (configurazione) -----------------------------------------
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.12.0
  GIT_SHALLOW TRUE
  SYSTEM)

# --- SQLite (persistenza) ---------------------------------------------------
FetchContent_Declare(sqlite3
  URL https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip
  URL_HASH SHA3_256=d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214)

FetchContent_MakeAvailable(fltk spdlog nlohmann_json sqlite3)

add_library(sqlite3_lib STATIC ${sqlite3_SOURCE_DIR}/sqlite3.c)
target_include_directories(sqlite3_lib SYSTEM PUBLIC ${sqlite3_SOURCE_DIR})
target_compile_definitions(sqlite3_lib PUBLIC
  SQLITE_THREADSAFE=1 SQLITE_DQS=0 SQLITE_DEFAULT_FOREIGN_KEYS=1 SQLITE_OMIT_LOAD_EXTENSION)
if(MSVC)
  target_compile_options(sqlite3_lib PRIVATE /W0)
endif()
add_library(im::sqlite3 ALIAS sqlite3_lib)
set_target_properties(sqlite3_lib PROPERTIES FOLDER "ThirdParty")

# --- mbedTLS e open62541 (OPC UA) -------------------------------------------
# mbedTLS fornisce firma e cifratura; open62541 genera parte del codice con Python 3.
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(MSVC_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
# open62541 esporta i propri target e pretende che lo facciano anche le sue dipendenze.
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(mbedtls
  URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
  URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
  SYSTEM)
FetchContent_MakeAvailable(mbedtls)

# Le variabili di FindMbedTLS indicano i target appena creati.
set(MBEDTLS_INCLUDE_DIRS "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(UA_ENABLE_ENCRYPTION "MBEDTLS" CACHE STRING "" FORCE)
# DISCOVERY resta attiva: senza, open62541 non compila il client.
foreach(option PUBSUB HISTORIZING JSON_ENCODING XML_ENCODING DIAGNOSTICS SUBSCRIPTIONS_EVENTS)
  set(UA_ENABLE_${option} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(open62541
  GIT_REPOSITORY https://github.com/open62541/open62541.git
  GIT_TAG v1.5.11
  GIT_SHALLOW TRUE
  GIT_SUBMODULES ""
  SYSTEM)
FetchContent_MakeAvailable(open62541)

# --- libplctag (EtherNet/IP) -------------------------------------------------
# Se ne usa solo la libreria statica: EXCLUDE_FROM_ALL lascia fuori strumenti e DLL.
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(USE_MEM_SANITIZERS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libplctag
  GIT_REPOSITORY https://github.com/libplctag/libplctag.git
  GIT_TAG v2.7.3
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR solo-download)
FetchContent_MakeAvailable(libplctag)
add_subdirectory("${libplctag_SOURCE_DIR}" "${libplctag_BINARY_DIR}" EXCLUDE_FROM_ALL)
add_library(plctag_headers INTERFACE)
target_include_directories(plctag_headers SYSTEM INTERFACE "${libplctag_SOURCE_DIR}/src")
target_link_libraries(plctag_headers INTERFACE plctag_static)
add_library(im::plctag ALIAS plctag_headers)
set_target_properties(plctag_static PROPERTIES FOLDER "ThirdParty")

# --- snap7 (Siemens S7) ------------------------------------------------------
# Il progetto non pubblica versioni ne' file CMake: si fissa il commit (1.4.3).
# Licenza LGPL: resta una DLL separata, sostituibile da chi riceve il programma.
FetchContent_Declare(snap7
  URL https://github.com/davenardella/snap7/archive/30f37da3114024a71ba93f7fd855c680b97a406f.tar.gz
  URL_HASH SHA256=2840d50a833d928e5175b8ccc5383fae0fcc3e826c07e60b2b4190a30c613c36)
FetchContent_MakeAvailable(snap7)
file(GLOB snap7_sources "${snap7_SOURCE_DIR}/src/core/*.cpp" "${snap7_SOURCE_DIR}/src/sys/*.cpp" "${snap7_SOURCE_DIR}/src/lib/*.cpp")
add_library(snap7 SHARED ${snap7_sources} "${snap7_SOURCE_DIR}/src/lib/snap7.def")
target_include_directories(snap7 PRIVATE "${snap7_SOURCE_DIR}/src/core" "${snap7_SOURCE_DIR}/src/sys" "${snap7_SOURCE_DIR}/src/lib")
target_include_directories(snap7 SYSTEM INTERFACE "${snap7_SOURCE_DIR}/release/wrappers/c-cpp")
target_link_libraries(snap7 PRIVATE ws2_32 winmm)
target_compile_options(snap7 PRIVATE /W0)
set_target_properties(snap7 PROPERTIES FOLDER "ThirdParty")
add_library(im::snap7 ALIAS snap7)
# Copia la DLL accanto a un eseguibile che legge i PLC.
function(im_copy_dlls target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:snap7> $<TARGET_FILE_DIR:${target}> VERBATIM)
endfunction()

# --- GoogleTest -------------------------------------------------------------
if(IM_BUILD_TESTS)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.18.0
    GIT_SHALLOW TRUE
    SYSTEM)
  FetchContent_MakeAvailable(googletest)
endif()
