# Tools and sources of the native part. One version of LLVM gives Clang, the code generator and
# the linker: bitcode is only guaranteed to be read by the version that wrote it.
set(CYAL_LLVM_VERSION 18.1.8)
set(CYAL_CYDSP_OLDEST 0.7.0)
set(CYAL_LLVM_ROOT "" CACHE PATH "Folder of LLVM ${CYAL_LLVM_VERSION}; searched when empty")
set(CYAL_CYDSP_SOURCE "${PROJECT_SOURCE_DIR}/../CyDSP" CACHE PATH "Sources of CyDSP ${CYAL_CYDSP_OLDEST} or later")
set(leave "\nTo build the language and its evaluator alone: -DCYAL_NATIVE=OFF")

set(candidates ${CYAL_LLVM_ROOT})
if(NOT candidates)
    set(candidates "$ENV{ProgramFiles}/LLVM-18" "$ENV{ProgramFiles}/LLVM")
endif()
set(CYAL_LLVM "")
foreach(folder IN LISTS candidates)
    if(NOT CYAL_LLVM AND EXISTS "${folder}/bin/clang++.exe")
        execute_process(COMMAND "${folder}/bin/clang++.exe" --version OUTPUT_VARIABLE version)
        if(version MATCHES "clang version ([0-9.]+)" AND CMAKE_MATCH_1 STREQUAL CYAL_LLVM_VERSION)
            cmake_path(SET CYAL_LLVM NORMALIZE "${folder}")
        endif()
    endif()
endforeach()
foreach(file IN ITEMS bin/clang++.exe bin/llvm-objcopy.exe bin/lld-link.exe bin/LLVM-C.dll)
    if(NOT CYAL_LLVM OR NOT EXISTS "${CYAL_LLVM}/${file}")
        message(FATAL_ERROR "LLVM ${CYAL_LLVM_VERSION} with ${file} is needed: set CYAL_LLVM_ROOT.${leave}")
    endif()
endforeach()
set(version "")
if(EXISTS "${CYAL_CYDSP_SOURCE}/CMakeLists.txt")
    file(STRINGS "${CYAL_CYDSP_SOURCE}/CMakeLists.txt" version REGEX "^project\\(CyDSP VERSION")
endif()
if(NOT version MATCHES "VERSION ([0-9.]+)" OR CMAKE_MATCH_1 VERSION_LESS CYAL_CYDSP_OLDEST)
    message(FATAL_ERROR "The sources of CyDSP ${CYAL_CYDSP_OLDEST} or later are needed: set CYAL_CYDSP_SOURCE.${leave}")
endif()
string(REGEX MATCH "VERSION ([0-9.]+)" version "${version}")
set(CYAL_CYDSP_VERSION ${CMAKE_MATCH_1}) # Written in every module.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CYAL_CYDSP_SOURCE}/CMakeLists.txt")
cmake_path(ABSOLUTE_PATH CYAL_CYDSP_SOURCE NORMALIZE OUTPUT_VARIABLE CYAL_CYDSP)
message(STATUS "CyAL: LLVM ${CYAL_LLVM_VERSION} in ${CYAL_LLVM}, CyDSP ${CYAL_CYDSP_VERSION} in ${CYAL_CYDSP}")

# The primitives, for the baseline of x86-64: a module runs on any machine of its platform.
set(folder "${PROJECT_BINARY_DIR}/support")
file(MAKE_DIRECTORY "${folder}")
set(source "${PROJECT_SOURCE_DIR}/support/Support.cpp")
set(flags --target=x86_64-pc-windows-msvc -std=c++20 -O2 -Wall -Wextra -Werror
    -ffp-contract=off # Strict arithmetic, as in the rest of CyAL.
    -fno-builtin-sin -fno-builtin-cos -fno-builtin-exp -fno-builtin-pow
    -fno-builtin-memcpy -fno-builtin-memset
    -fno-exceptions -fno-rtti -fno-threadsafe-statics
    -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH # Headers of a recent Visual Studio.
    -include "${PROJECT_SOURCE_DIR}/support/Names.h"
    -I "${PROJECT_SOURCE_DIR}/src" -I "${PROJECT_SOURCE_DIR}/include"
    -isystem "${CYAL_CYDSP}/include")
add_custom_command(OUTPUT "${folder}/Support.bc"
    COMMAND "${CYAL_LLVM}/bin/clang++.exe" ${flags} -DCYAL_BITCODE -emit-llvm
            -MD -MF "${folder}/Support.bc.d" -MT support/Support.bc -c "${source}" -o "${folder}/Support.bc"
    MAIN_DEPENDENCY "${source}" DEPFILE "${folder}/Support.bc.d"
    COMMENT "Primitives as bitcode" VERBATIM)
# Without the instructions left for a linker, such as the C library to use: the application decides.
add_custom_command(OUTPUT "${folder}/CyALPrimitives.obj"
    COMMAND "${CYAL_LLVM}/bin/clang++.exe" ${flags}
            -MD -MF "${folder}/Support.obj.d" -MT support/CyALPrimitives.obj -c "${source}" -o "${folder}/Support.obj"
    COMMAND "${CYAL_LLVM}/bin/llvm-objcopy.exe" --remove-section=.drectve
            "${folder}/Support.obj" "${folder}/CyALPrimitives.obj"
    DEPENDS "${source}" DEPFILE "${folder}/Support.obj.d"
    COMMENT "Primitives for the evaluator" VERBATIM)
add_custom_command(OUTPUT "${folder}/SupportBitcode.cpp"
    COMMAND ${CMAKE_COMMAND} -DINPUT=${folder}/Support.bc -DOUTPUT=${folder}/SupportBitcode.cpp
            -P "${PROJECT_SOURCE_DIR}/cmake/Embed.cmake"
    DEPENDS "${folder}/Support.bc" "${PROJECT_SOURCE_DIR}/cmake/Embed.cmake" VERBATIM)
set_source_files_properties("${folder}/CyALPrimitives.obj" PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
set(CYAL_SUPPORT "${folder}")
