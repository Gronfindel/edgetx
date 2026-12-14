
if(Qt6Widgets_FOUND)
  add_library(gtests-companion-lib STATIC EXCLUDE_FROM_ALL
    ${googletest_SOURCE_DIR}/googletest/src/gtest-all.cc
  )
  target_include_directories(gtests-companion-lib PRIVATE
    ${googletest_SOURCE_DIR}/googletest
  )
  add_definitions(-DGTESTS)

  set(TESTS_PATH ${COMPANION_SRC_DIRECTORY}/tests)
  set(RADIO_TESTS_PATH ${RADIO_SRC_DIR}/tests)
  configure_file(${TESTS_PATH}/location.h.in ${CMAKE_CURRENT_BINARY_DIR}/location.h @ONLY)

  include_directories(${CMAKE_CURRENT_BINARY_DIR})

  file(GLOB TEST_SRC_FILES ${TESTS_PATH}/*.cpp)

  set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG} -O0")
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -O0 ${WARNING_FLAGS}")

  add_executable(gtests-companion EXCLUDE_FROM_ALL ${TEST_SRC_FILES} ${COMPANION_SRC_DIRECTORY}/logcsv.cpp ${CMAKE_CURRENT_SOURCE_DIR}/location.h.in)
  add_dependencies(gtests-companion gtests-companion-lib)
  target_link_libraries(gtests-companion gtests-companion-lib simulation firmwares storage common)
  # The legacy conversion suite currently does not build on all supported platforms.
  # Keep the log viewer's tests independently runnable without hiding those failures.
  add_executable(gtests-logviewer EXCLUDE_FROM_ALL
    logviewer/main.cpp logdata.cpp logcsv_tests.cpp ${COMPANION_SRC_DIRECTORY}/logcsv.cpp)
  target_include_directories(gtests-logviewer PRIVATE ${googletest_SOURCE_DIR}/googletest/include)
  target_link_libraries(gtests-logviewer PRIVATE gtests-companion-lib Qt::Core Qt::Widgets Qt::PrintSupport)
  message(STATUS "Added optional gtests-companion target")
else()
  message(WARNING "WARNING: gtests target will not be available (check that QtWidgets are configured).")
endif()
