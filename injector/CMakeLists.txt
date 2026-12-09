add_executable(robx-inject main.cpp)
target_link_libraries(robx-inject PRIVATE dl)
target_compile_options(robx-inject PRIVATE -Wall -Wextra -mbranch-protection=standard)
target_link_options(robx-inject PRIVATE -Wl,-z,force-bti)
