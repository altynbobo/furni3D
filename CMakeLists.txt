cmake_minimum_required(VERSION 3.21)
project(Furni3D VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(F3D_BUILD_APP "Собирать настольное приложение" ON)
option(F3D_BUILD_TESTS "Собирать тесты" ON)

if(MSVC)
  add_compile_options(/utf-8 /W3 /permissive- /MP)
  add_compile_definitions(_USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Concurrent PrintSupport)
find_package(OpenCASCADE CONFIG REQUIRED)
message(STATUS "OpenCASCADE ${OpenCASCADE_VERSION}: ${OpenCASCADE_INCLUDE_DIR}")

# Модули OCCT, которые реально используются (без Draw и ненужных подсистем)
set(F3D_OCCT_LIBS
  ${OpenCASCADE_FoundationClasses_LIBRARIES}
  ${OpenCASCADE_ModelingData_LIBRARIES}
  ${OpenCASCADE_ModelingAlgorithms_LIBRARIES}
  ${OpenCASCADE_Visualization_LIBRARIES}
  ${OpenCASCADE_ApplicationFramework_LIBRARIES}
  ${OpenCASCADE_DataExchange_LIBRARIES})

# ---- ядро модели: без Qt и без OCCT (переносимо, тестируемо) ----
add_library(f3d_model STATIC
  src/core/Id.cpp src/core/Expression.cpp src/core/Parameters.cpp
  src/furniture/Model.cpp src/furniture/CabinetGenerator.cpp src/furniture/Layout.cpp src/furniture/Kitchen.cpp src/furniture/Checks.cpp src/furniture/Snap.cpp src/furniture/PartTransform.cpp src/furniture/Contour.cpp src/furniture/Carpentry.cpp src/furniture/Opening.cpp src/furniture/Room.cpp src/furniture/Hardware.cpp src/furniture/Joints.cpp
  src/drawing/PartDrawing.cpp src/drawing/DrawingDoc.cpp src/drawing/AssemblyDrawing.cpp)
target_include_directories(f3d_model PUBLIC src)

# ---- хранение и документы (Qt Core: JSON) ----
add_library(f3d_io STATIC src/io/ProjectFile.cpp src/io/Specification.cpp src/io/Templates.cpp src/io/Archive.cpp src/io/Examples.cpp src/io/ModuleLibrary.cpp)
target_link_libraries(f3d_io PUBLIC f3d_model Qt6::Core)

# ---- геометрическое ядро OCCT ----
add_library(f3d_geom STATIC src/geom/ShapeBuilder.cpp src/geom/Exchange.cpp)
target_include_directories(f3d_geom SYSTEM PUBLIC ${OpenCASCADE_INCLUDE_DIR})
target_link_libraries(f3d_geom PUBLIC f3d_model ${F3D_OCCT_LIBS})

# ---- консольный замер производительности (этап 1 ТЗ) ----
add_executable(furni3d_bench tools/bench/bench.cpp)
target_link_libraries(furni3d_bench PRIVATE f3d_geom f3d_io)

if(F3D_BUILD_APP)
  add_executable(Furni3D WIN32
    src/app/main.cpp
    src/app/MainWindow.cpp src/app/MainWindow.h
    src/app/OcctView.cpp src/app/OcctView.h
    src/app/OffscreenWindow.cpp src/app/OffscreenWindow.h
    src/app/SceneController.cpp src/app/SceneController.h
    src/app/PropertyPanel.cpp src/app/PropertyPanel.h
    src/app/ContourDialog.cpp src/app/ContourDialog.h
    src/app/LibraryPanel.cpp src/app/LibraryPanel.h
    src/app/RadialMenu.cpp src/app/RadialMenu.h
    src/app/UnderlayDialog.cpp src/app/UnderlayDialog.h
    src/app/CommandPalette.cpp src/app/CommandPalette.h
    src/app/Theme.cpp src/app/Theme.h
    src/app/DrawingDialog.cpp src/app/DrawingDialog.h
    src/app/DrawingEditor.cpp src/app/DrawingEditor.h
    src/app/HardwareCatalog.cpp src/app/HardwareCatalog.h
    resources/furni3d.qrc)
  target_link_libraries(Furni3D PRIVATE f3d_geom f3d_io Qt6::Widgets Qt6::Concurrent Qt6::PrintSupport)
  if(WIN32)
    set_target_properties(Furni3D PROPERTIES WIN32_EXECUTABLE ON)
  endif()
endif()

if(F3D_BUILD_TESTS)
  enable_testing()
  foreach(t test_expression test_cabinet test_projectfile test_geometry test_snap test_room test_drawing test_edits test_templates test_hardware test_joints test_mates test_layout test_fronts test_drawers test_kitchen test_edges test_acceptance3 test_modules test_components test_hwedit test_transform test_contour test_carpentry test_linked test_opening test_underlay)
    add_executable(${t} tests/${t}.cpp)
    target_link_libraries(${t} PRIVATE f3d_geom f3d_io)
    add_test(NAME ${t} COMMAND ${t})
  endforeach()
endif()
