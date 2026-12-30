function(ki_add_fuzzer name)
  add_executable(ki_fuzz_${name} ${name}.cpp)
  target_link_libraries(ki_fuzz_${name} PRIVATE ki_detail ki_detail_strings ${ARGN})
  target_link_options(ki_fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

ki_add_fuzzer(http1_parser ki_testing_parser)
ki_add_fuzzer(file_headers)
