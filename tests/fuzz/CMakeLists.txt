# A fuzzer is part of module ki, with ki compiled into it, because it tests private code.
function(ki_add_fuzzer name)
  add_executable(ki_fuzz_${name} ${name}.cpp)
  ki_embed(ki_fuzz_${name})
  target_link_options(ki_fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

ki_add_fuzzer(http1_parser)
ki_add_fuzzer(file_headers)
