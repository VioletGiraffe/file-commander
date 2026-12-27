TEMPLATE = lib
TARGET   = pluginapi

include(../config.pri)

# The plugin interfaces, the engine that loads plugins and the thumbnail provider: the only part of the core built with widgets
QT *= gui widgets

INCLUDEPATH += ../../image-processing

DESTDIR = ../../bin/$${OUTPUT_DIR}
OBJECTS_DIR = ../../build/$${OUTPUT_DIR}/$${TARGET}
MOC_DIR     = ../../build/$${OUTPUT_DIR}/$${TARGET}
UI_DIR      = ../../build/$${OUTPUT_DIR}/$${TARGET}
RCC_DIR     = ../../build/$${OUTPUT_DIR}/$${TARGET}

include(../src/plugininterface/plugininterface.pri)
include(../src/pluginengine/pluginengine.pri)
