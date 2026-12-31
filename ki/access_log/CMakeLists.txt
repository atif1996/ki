ki_add_library(access_log
  MODULES access_log.ixx
  SOURCES access_log.cpp
  TESTS access_log.test.cpp
  PUBLIC_DEPS ki::ki ki::log
  TEST_DEPS ki::test)
