cmake_minimum_required(VERSION 3.16)
project(diagrams VERSION 0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Quick)
find_package(ZLIB REQUIRED)
qt_standard_project_setup(REQUIRES 6.5)
add_subdirectory(../kit Kit)                                   # sleep, the panel, the keyboard: shared by our apps

set(core src/xml.cpp src/style.cpp src/shapes.cpp src/route.cpp src/document.cpp src/sketch.cpp src/picture.cpp src/bookshelf.cpp)
set(app src/trace.cpp src/trace.h src/canvas.cpp src/canvas.h src/library.cpp src/library.h src/pen.cpp src/pen.h)

qt_add_executable(diagrams src/main.cpp ${core})
qt_add_qml_module(diagrams URI Diagrams VERSION 1.0
    QML_FILES qml/Main.qml qml/Button.qml qml/FilesPage.qml qml/ShapesPanel.qml qml/SelectionBar.qml qml/TextEntry.qml qml/Scroller.qml qml/Tool.qml qml/SideBar.qml qml/Menu.qml
    SOURCES ${app})
target_include_directories(diagrams PRIVATE src)
qt_add_resources(diagrams assets PREFIX / FILES assets/shapes.json assets/stencils.json assets/templates/flowchart.drawio assets/templates/org-chart.drawio assets/templates/mind-map.drawio assets/templates/swimlanes.drawio assets/templates/timeline.drawio assets/templates/kanban.drawio)
target_link_libraries(diagrams PRIVATE Qt6::Quick ZLIB::ZLIB kit kitplugin)

option(TESTS "Build the tests (on a computer)" OFF)
if(TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_executable(diagrams_test tests/test.cpp ${core} ${app})
    target_include_directories(diagrams_test PRIVATE src)
    qt_add_resources(diagrams_test assets PREFIX / FILES assets/shapes.json assets/stencils.json assets/templates/flowchart.drawio assets/templates/org-chart.drawio assets/templates/mind-map.drawio assets/templates/swimlanes.drawio assets/templates/timeline.drawio assets/templates/kanban.drawio)
    target_link_libraries(diagrams_test PRIVATE Qt6::Quick Qt6::Test ZLIB::ZLIB kit)
    add_test(NAME diagrams COMMAND diagrams_test)
endif()
