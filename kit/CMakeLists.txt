# What every app of ours is built on: sleep as the reader does it, the panel's refresh modes, the keyboard.
# An app adds it with add_subdirectory(../kit Kit), links kit and kitplugin, and says Q_IMPORT_QML_PLUGIN(KitPlugin).
qt_add_library(kit STATIC)
qt_add_qml_module(kit URI Kit VERSION 1.0
    QML_FILES qml/AppWindow.qml qml/Keyboard.qml
    SOURCES src/app.cpp src/app.h src/epaper.cpp src/epaper.h src/power.cpp src/power.h src/refreshmode.cpp src/refreshmode.h)
target_include_directories(kit PUBLIC src)
target_link_libraries(kit PUBLIC Qt6::Quick)
