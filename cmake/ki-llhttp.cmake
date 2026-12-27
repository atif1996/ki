# vcpkg's llhttp exports llhttp::llhttp_shared or llhttp::llhttp_static; Conan's exports llhttp::llhttp, the name
# ki links. The installed ki-config.cmake includes this file too.
if(NOT TARGET llhttp::llhttp)
  add_library(llhttp::llhttp INTERFACE IMPORTED)
  if(TARGET llhttp::llhttp_shared)
    target_link_libraries(llhttp::llhttp INTERFACE llhttp::llhttp_shared)
  else()
    target_link_libraries(llhttp::llhttp INTERFACE llhttp::llhttp_static)
  endif()
endif()
