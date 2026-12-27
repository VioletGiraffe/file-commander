# Links the plugin API library (the plugin interfaces, the plugin engine and the thumbnail provider) and the core it builds on, core.pri included.
# Must be included after the LIBS of anything that links against it: see file-operations/libraries/fileoperations.pri.
# Requires a plugin's DEFINES += PLUGIN_MODULE before it.

QT *= core gui widgets

# pluginapi uses qtutils: GNU ld requires a library after those that use it
LIBS += -L$$PWD/../bin/$${OUTPUT_DIR} -lpluginapi -lqtutils

mac*|linux*|freebsd{
	PRE_TARGETDEPS += $$PWD/../bin/$${OUTPUT_DIR}/libpluginapi.a
}

# The plugin engine uses image-processing. Plugins don't contain the engine, and scale images through CPluginProxy.
!contains(DEFINES, PLUGIN_MODULE) {
	LIBS += -limage-processing
	mac*|linux*|freebsd: PRE_TARGETDEPS += $$PWD/../bin/$${OUTPUT_DIR}/libimage-processing.a
}

# A plugin exports only its entry points. Otherwise macOS's loader binds the plugin's template and inline functions to the app's copies,
# and those check the app's own copy of a class's metaobject: each module links its own copy of the static libraries.
mac*:contains(DEFINES, PLUGIN_MODULE): QMAKE_LFLAGS += -Wl,-exported_symbol,_pluginInterfaceVersion -Wl,-exported_symbol,_createPlugin

include($$PWD/core.pri)
