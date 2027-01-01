# Our own voice model's trainer. Built by itself, as it needs LibTorch (a gigabyte that Studio doesn't):
#   cmake -S train -B build/train -DLIBTORCH=D:/path/to/libtorch
#   cmake --build build/train --config Release
cmake_minimum_required(VERSION 3.20)
project(voice-trainer CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(LIBTORCH "" CACHE PATH "The unpacked LibTorch folder (with include and lib)")
if(NOT EXISTS "${LIBTORCH}/lib/torch.lib")
  message(FATAL_ERROR "Give -DLIBTORCH=<the unpacked libtorch folder>")
endif()

add_executable(voice-trainer trainer.cpp)
# Linked by hand: LibTorch's own CMake files want the whole CUDA toolkit, and only its DLLs are needed.
target_include_directories(voice-trainer SYSTEM PRIVATE "${LIBTORCH}/include" "${LIBTORCH}/include/torch/csrc/api/include")
target_link_libraries(voice-trainer PRIVATE "${LIBTORCH}/lib/torch.lib" "${LIBTORCH}/lib/torch_cpu.lib" "${LIBTORCH}/lib/c10.lib")
if(EXISTS "${LIBTORCH}/lib/torch_cuda.lib")
  target_link_libraries(voice-trainer PRIVATE "${LIBTORCH}/lib/torch_cuda.lib" "${LIBTORCH}/lib/c10_cuda.lib")
  # Without this the linker drops the card's library as unused, and there is no card.
  target_link_options(voice-trainer PRIVATE "/INCLUDE:?warp_size@cuda@at@@YAHXZ")
endif()
target_compile_options(voice-trainer PRIVATE /W0 /permissive- /utf-8 /bigobj)
add_custom_command(TARGET voice-trainer POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${LIBTORCH}/lib" "$<TARGET_FILE_DIR:voice-trainer>"
  VERBATIM)
# NVIDIA's libraries (cuDNN, cuBLAS and the rest), which LibTorch's zip leaves out: a folder of their DLLs.
set(NVIDIA_LIBS "" CACHE PATH "Folder of NVIDIA's DLLs, if they aren't on the PATH")
if(NVIDIA_LIBS)
  add_custom_command(TARGET voice-trainer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${NVIDIA_LIBS}" "$<TARGET_FILE_DIR:voice-trainer>"
    VERBATIM)
endif()
