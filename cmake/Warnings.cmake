# Within BUILD_INTERFACE, because CMake would otherwise compile an installed module with these options in the consumer.
function(ki_target_warnings target)
  if(NOT PROJECT_IS_TOP_LEVEL)
    # CMake builds modules a second time for targets with other options, and on Windows in the wrong order.
    return()
  endif()
  if(MSVC)
    # C4251/C4275 flag standard-library members and bases of exported classes; they are false alarms when ki
    # and its users share a compiler and standard library, which a C++ library ABI already requires.
    target_compile_options(${target} PRIVATE
      "$<BUILD_INTERFACE:/W4;/permissive-;/utf-8;/wd4251;/wd4275;$<$<BOOL:${KI_WARNINGS_AS_ERRORS}>:/WX>>")
  else()
    target_compile_options(${target} PRIVATE
      "$<BUILD_INTERFACE:-Wall;-Wextra;-Wpedantic;-Wconversion;-Wshadow;$<$<BOOL:${KI_WARNINGS_AS_ERRORS}>:-Werror>>")
  endif()
endfunction()

# ki_coroutine_sources turns off two warnings for sources of the calling directory in which GCC 15 raises them falsely,
# about coroutine frames, once it inlines Asio's.
function(ki_coroutine_sources)
  set_property(SOURCE ${ARGN} APPEND PROPERTY COMPILE_OPTIONS
    $<$<CXX_COMPILER_ID:GNU>:-Wno-maybe-uninitialized>
    $<$<CXX_COMPILER_ID:GNU>:-Wno-mismatched-new-delete>)
endfunction()
