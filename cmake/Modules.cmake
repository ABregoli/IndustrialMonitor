# Un target per modulo: le dipendenze dichiarate qui sono quelle dell'architettura,
# e un'inclusione non prevista si traduce in un errore di collegamento.
function(im_module name)
  cmake_parse_arguments(ARG "" "" "SOURCES;PUBLIC;PRIVATE" ${ARGN})
  file(GLOB headers CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/include/${name}/*.h")
  add_library(im_${name} STATIC ${ARG_SOURCES} ${headers})
  add_library(im::${name} ALIAS im_${name})
  target_include_directories(im_${name} PUBLIC "${CMAKE_SOURCE_DIR}/include")
  target_link_libraries(im_${name} PUBLIC ${ARG_PUBLIC} PRIVATE ${ARG_PRIVATE})
  target_compile_definitions(im_${name} PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
  if(MSVC)
    target_compile_options(im_${name} PUBLIC /utf-8 PRIVATE /W4 /permissive- /MP)
  endif()
  set_target_properties(im_${name} PROPERTIES FOLDER "Modules")
endfunction()

im_module(logging SOURCES src/logging/Log.cpp PUBLIC spdlog::spdlog)

# Tipi di dominio, tempo, configurazione, primitive di concorrenza.
im_module(core
  SOURCES src/core/Types.cpp src/core/Time.cpp src/core/Csv.cpp src/core/Filter.cpp src/core/Config.cpp src/core/TaskWorker.cpp
          src/core/DataDirectory.cpp
  PUBLIC im::logging PRIVATE nlohmann_json::nlohmann_json)

im_module(oee SOURCES src/oee/OeeCalculator.cpp src/oee/ShiftCalendar.cpp PUBLIC im::core)
im_module(machines SOURCES src/machines/MachineManager.cpp PUBLIC im::core)
im_module(production SOURCES src/production/ProductionManager.cpp PUBLIC im::core im::oee)
im_module(alarms SOURCES src/alarms/AlarmManager.cpp src/alarms/AlarmStatistics.cpp PUBLIC im::core)

im_embed_migrations("${CMAKE_BINARY_DIR}/generated/Migrations.generated.h")
im_module(database
  SOURCES src/database/Database.cpp src/database/Migrations.cpp src/database/Repository.cpp src/database/DatabaseWorker.cpp
  PUBLIC im::core PRIVATE im::sqlite3)
target_include_directories(im_database PRIVATE "${CMAKE_BINARY_DIR}/generated")

im_module(communication
  SOURCES src/communication/AcquisitionService.cpp src/communication/TcpConnect.cpp src/communication/ModbusTcpClient.cpp src/communication/ModbusDataProvider.cpp
          src/communication/OpcUaClient.cpp src/communication/PlcDataProvider.cpp src/communication/CompositeDataProvider.cpp
          src/communication/PlcExplorer.cpp src/communication/EtherNetIpClient.cpp
          src/communication/MemoryClient.cpp src/communication/SchneiderClient.cpp src/communication/SiemensClient.cpp
  PUBLIC im::core PRIVATE ws2_32 im::snap7 open62541::open62541 im::plctag nlohmann_json::nlohmann_json)
im_module(simulator
  SOURCES src/simulator/SimulationEngine.cpp src/simulator/SimulatorDataProvider.cpp
  PUBLIC im::core im::communication)
im_module(analytics
  SOURCES src/analytics/Analytics.cpp src/analytics/Insights.cpp
  PUBLIC im::core im::oee im::alarms im::database)
im_module(export
  SOURCES src/export/PdfWriter.cpp src/export/ReportGenerator.cpp
  PUBLIC im::analytics)

# Radice di composizione: l'unico modulo non grafico che conosce tutti gli altri.
im_module(app
  SOURCES src/core/Application.cpp src/core/DataProcessor.cpp
  PUBLIC im::machines im::production im::alarms im::database im::communication im::simulator im::analytics im::export)

# Accesso degli utenti e collegamento fra client e server.
im_module(auth SOURCES src/auth/UserStore.cpp PUBLIC im::core im::database PRIVATE bcrypt)
im_module(network
  SOURCES src/network/SecureChannel.cpp src/network/PlantServer.cpp src/network/RemotePlant.cpp src/network/SignIn.cpp
  PUBLIC im::app im::auth PRIVATE ws2_32 bcrypt advapi32 mbedtls mbedx509 mbedcrypto)

# --- Interfaccia grafica -------------------------------------------------------
# ChartEngine dipende solo dalle primitive di base, non dal dominio applicativo.
im_module(charts
  SOURCES src/charts/ChartDataModel.cpp src/charts/ChartInteraction.cpp src/charts/ChartFilterManager.cpp src/charts/BaseChart.cpp
          src/charts/LineChart.cpp src/charts/BarChart.cpp src/charts/PieChart.cpp src/charts/HeatmapChart.cpp src/charts/TimelineChart.cpp
          src/charts/ChartExport.cpp src/charts/ChartEngine.cpp
  PUBLIC im::core fltk::fltk fltk::images)
im_module(ui
  SOURCES src/ui/Theme.cpp src/ui/Widgets.cpp src/ui/Shell.cpp src/ui/FltkDispatcher.cpp
  PUBLIC im::charts PRIVATE nlohmann_json::nlohmann_json)
im_module(dashboard
  SOURCES src/dashboard/Presenter.cpp src/dashboard/Page.cpp src/dashboard/DashboardPage.cpp src/dashboard/DashboardLayout.cpp src/dashboard/MachinesPage.cpp src/dashboard/LinesPage.cpp
          src/dashboard/OeePage.cpp src/dashboard/AlarmsPage.cpp src/dashboard/EventsPage.cpp src/dashboard/ReportsPage.cpp src/dashboard/SettingsPage.cpp
          src/dashboard/UsersPage.cpp src/dashboard/MappingPage.cpp src/dashboard/SetupPage.cpp src/dashboard/LoginWindow.cpp
          src/dashboard/MainWindow.cpp
  PUBLIC im::app im::network im::ui)
