include(GoogleTest)

function(im_test name)
  cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE ${ARG_LIBS} GTest::gtest_main)
  target_compile_definitions(${name} PRIVATE IM_CONFIG_DIR="${CMAKE_SOURCE_DIR}/config")
  target_compile_options(${name} PRIVATE /W4 /permissive- /MP)
  im_copy_dlls(${name})
  set_target_properties(${name} PROPERTIES FOLDER "Tests")
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
endfunction()

im_test(unit_tests
  SOURCES unit/OeeTests.cpp unit/ProductionTests.cpp unit/AlarmTests.cpp unit/CoreTests.cpp unit/SimulatorTests.cpp unit/ExportTests.cpp unit/ChartTests.cpp unit/AuthTests.cpp
  LIBS im::app im::network im::charts)
im_test(integration_tests
  SOURCES integration/DatabaseTests.cpp integration/CommunicationTests.cpp integration/OpcUaTests.cpp integration/EtherNetIpTests.cpp integration/MemoryClientTests.cpp integration/ApplicationTests.cpp integration/NetworkTests.cpp
  LIBS im::app im::network ws2_32 im::snap7 open62541::open62541)
im_test(gui_tests
  SOURCES integration/ChartWidgetTests.cpp integration/DashboardTests.cpp
  LIBS im::dashboard)

# PLC simulato per provare a mano la pagina "Variabili PLC": opcua_demo_server [porta]
add_executable(opcua_demo_server integration/OpcUaDemoServer.cpp)
target_link_libraries(opcua_demo_server PRIVATE GTest::gtest ws2_32 open62541::open62541)
target_compile_options(opcua_demo_server PRIVATE /W4 /permissive- /utf-8)
set_target_properties(opcua_demo_server PROPERTIES FOLDER "Tests")

# Lo stesso con un PLC EtherNet/IP: eip_demo_server [porta]
add_executable(eip_demo_server integration/EipDemoServer.cpp)
target_link_libraries(eip_demo_server PRIVATE ws2_32)
target_compile_definitions(eip_demo_server PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(eip_demo_server PRIVATE /W4 /permissive- /utf-8)
set_target_properties(eip_demo_server PROPERTIES FOLDER "Tests")

# PLC Schneider e Siemens insieme: memory_demo_server [porta Modbus] [porta S7]
add_executable(memory_demo_server integration/MemoryDemoServer.cpp)
target_link_libraries(memory_demo_server PRIVATE ws2_32 im::snap7)
target_compile_definitions(memory_demo_server PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(memory_demo_server PRIVATE /W4 /permissive- /utf-8)
im_copy_dlls(memory_demo_server)
set_target_properties(memory_demo_server PROPERTIES FOLDER "Tests")
