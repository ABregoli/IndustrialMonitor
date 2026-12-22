include(GoogleTest)

function(im_test name)
  cmake_parse_arguments(ARG "" "" "SOURCES;LIBS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE ${ARG_LIBS} GTest::gtest_main)
  target_compile_definitions(${name} PRIVATE IM_CONFIG_DIR="${CMAKE_SOURCE_DIR}/config")
  target_compile_options(${name} PRIVATE /W4 /permissive- /MP)
  set_target_properties(${name} PROPERTIES FOLDER "Tests")
  gtest_discover_tests(${name} DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
endfunction()

im_test(unit_tests
  SOURCES unit/OeeTests.cpp unit/ProductionTests.cpp unit/AlarmTests.cpp unit/CoreTests.cpp unit/SimulatorTests.cpp unit/ExportTests.cpp unit/ChartTests.cpp unit/AuthTests.cpp
  LIBS im::app im::network im::charts)
im_test(integration_tests
  SOURCES integration/DatabaseTests.cpp integration/CommunicationTests.cpp integration/OpcUaTests.cpp integration/ApplicationTests.cpp integration/NetworkTests.cpp
  LIBS im::app im::network ws2_32 open62541::open62541)
im_test(gui_tests
  SOURCES integration/ChartWidgetTests.cpp
  LIBS im::charts)
