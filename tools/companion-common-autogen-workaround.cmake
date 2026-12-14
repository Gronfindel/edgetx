# Work around the Ninja hwdefs.qrc/common_autogen dependency cycle.
# The common target already generates its moc sources with qt_wrap_cpp.
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL set_target_properties common PROPERTIES AUTOMOC OFF AUTOUIC OFF)
