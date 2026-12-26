# What a fuzzer tests is compiled into it, so that it is instrumented whatever flags ki was built with.
function(ki_add_fuzzer name)
  add_executable(ki_fuzz_${name} ${name}.cpp ${ARGN})
  target_include_directories(ki_fuzz_${name} PRIVATE ../support)
  target_link_libraries(ki_fuzz_${name} PRIVATE ki::ki llhttp::llhttp)
  target_compile_options(ki_fuzz_${name} PRIVATE
    -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined)
  target_link_options(ki_fuzz_${name} PRIVATE -fsanitize=fuzzer,address,undefined)
endfunction()

set(detail "${PROJECT_SOURCE_DIR}/ki/detail")
ki_add_fuzzer(http1_parser "${detail}/http1_parser.cpp")
ki_add_fuzzer(file_headers "${detail}/byte_range.cpp" "${detail}/http_date.cpp")
