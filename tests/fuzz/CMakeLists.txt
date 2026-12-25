# The parser is compiled into its fuzzer, so that it is instrumented whatever flags ki was built with.
add_executable(ki_fuzz_http1_parser http1_parser.cpp "${PROJECT_SOURCE_DIR}/ki/detail/http1_parser.cpp")
target_include_directories(ki_fuzz_http1_parser PRIVATE ../support)
target_link_libraries(ki_fuzz_http1_parser PRIVATE ki::ki llhttp::llhttp)
target_compile_options(ki_fuzz_http1_parser PRIVATE -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined)
target_link_options(ki_fuzz_http1_parser PRIVATE -fsanitize=fuzzer,address,undefined)
