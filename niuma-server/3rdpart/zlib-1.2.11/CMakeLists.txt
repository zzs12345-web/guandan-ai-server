# GCC 15 (C23) 兼容：zlib 1.2.11 的 K&R 代码 implicit declaration 会被当 error，降回 warning
add_compile_options(-Wno-error=implicit-function-declaration)
# source files
file(GLOB ZLIB_SRC_LIST
  ${CMAKE_CURRENT_SOURCE_DIR}/*/*.c
  ${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/*/*.h)

assign_folder_group(${ZLIB_SRC_LIST})

# target
add_library(zlib STATIC ${ZLIB_SRC_LIST})

target_compile_options(zlib PRIVATE ${COMPILE_OPTIONS_DEFAULT})
target_include_directories(zlib PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>")

update_cached_list(3RDPART_LIBRARIES zlib)