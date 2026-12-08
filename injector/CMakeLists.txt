add_executable(robx-inject main.cpp)
target_link_libraries(robx-inject PRIVATE dl)
target_compile_options(robx-inject PRIVATE -Wall -Wextra)
