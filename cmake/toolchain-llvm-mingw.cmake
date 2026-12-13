# Cross-compile to Windows x86-64 with llvm-mingw (used inside the build container).
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(FV_TRIPLE x86_64-w64-mingw32)
set(CMAKE_C_COMPILER   ${FV_TRIPLE}-clang)
set(CMAKE_CXX_COMPILER ${FV_TRIPLE}-clang++)
set(CMAKE_RC_COMPILER  ${FV_TRIPLE}-windres)

if(DEFINED ENV{LLVM_MINGW_ROOT})
  set(FV_LLVM_MINGW_ROOT $ENV{LLVM_MINGW_ROOT})
else()
  set(FV_LLVM_MINGW_ROOT /opt/llvm-mingw)
endif()

set(CMAKE_FIND_ROOT_PATH ${FV_LLVM_MINGW_ROOT}/${FV_TRIPLE})
# Host programs (python for glad's generator) come from the container; libraries
# and headers only from the Windows sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
