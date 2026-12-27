cmake_minimum_required(VERSION 3.24)
project(CyAL VERSION 0.8.0 LANGUAGES CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
option(CYAL_BUILD_TOOLS "Build the cyalc command line tool" ${PROJECT_IS_TOP_LEVEL})
option(CYAL_NATIVE "Machine code with LLVM, and the functions to import with CyDSP" ${PROJECT_IS_TOP_LEVEL})
option(CYAL_BUILD_TESTS "Build the regression suites" ${PROJECT_IS_TOP_LEVEL})
set(CYAL_CYAUDIOCORE_SOURCE "" CACHE PATH "Sources of CyAudioCore, to test the optional adapter")
option(CYAL_WARNINGS_AS_ERRORS "Refuse compiler warnings" OFF)
option(CYAL_SANITIZE_ADDRESS "Instrument an explicit validation build" OFF)

function(cyal_options target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    # Strict arithmetic is part of the language: no fast-math, no FMA contraction.
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /fp:precise)
        if(CYAL_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        if(CYAL_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -ffp-contract=off)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(${target} PRIVATE /clang:-ffp-contract=off)
    endif()
    if(CYAL_SANITIZE_ADDRESS)
        target_compile_options(${target} PRIVATE -fsanitize=address)
        if(NOT MSVC)
            target_link_options(${target} PRIVATE -fsanitize=address)
        endif()
    endif()
endfunction()

if(CYAL_NATIVE)
    include(cmake/Native.cmake)
endif()

find_package(Threads REQUIRED)
add_library(CyAL STATIC
    src/Diagnostic.cpp
    src/Document.cpp
    src/Executable.cpp
    src/Fingerprint.cpp
    src/Instance.cpp
    src/Json.cpp
    src/Layout.cpp
    src/Library.cpp
    src/Loader.cpp
    src/Program.cpp
    src/Resource.cpp
    src/Source.cpp
    src/edit/Operations.cpp
    src/edit/TextEdits.cpp
    src/live/Builder.cpp
    src/live/Cache.cpp
    src/live/Player.cpp
    src/live/Process.cpp
    src/plan/CompiledEntry.cpp
    src/plan/Evaluator.cpp
    src/plan/Lowering.cpp
    src/primitives/Primitives.cpp
    src/semantics/Analyzer.cpp
    src/syntax/Lexer.cpp
    src/syntax/Parser.cpp
)
add_library(CyAL::CyAL ALIAS CyAL)
cyal_options(CyAL)
target_include_directories(CyAL
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE src)
target_link_libraries(CyAL PUBLIC Threads::Threads)
target_compile_definitions(CyAL PRIVATE CYAL_VERSION="${PROJECT_VERSION}")
if(CYAL_NATIVE)
    target_compile_definitions(CyAL PRIVATE CYAL_NATIVE)
    target_sources(CyAL PRIVATE "${CYAL_SUPPORT}/CyALPrimitives.obj")
    # Used by tools and hosts that compile; a host that only plays modules does not need it.
    add_library(CyALNative STATIC
        src/native/Generator.cpp
        src/native/Jit.cpp
        src/native/Linker.cpp
        src/native/Llvm.cpp
        "${CYAL_SUPPORT}/SupportBitcode.cpp")
    cyal_options(CyALNative)
    target_link_libraries(CyALNative PUBLIC CyAL)
    target_include_directories(CyALNative PRIVATE src)
    target_compile_definitions(CyALNative PRIVATE CYAL_LLVM_VERSION="${CYAL_LLVM_VERSION}"
        CYAL_LLVM_FOLDER="${CYAL_LLVM}/bin" CYAL_CYDSP_VERSION="${CYAL_CYDSP_VERSION}")
endif()

if(CYAL_BUILD_TOOLS)
    add_executable(cyalc tools/cyalc.cpp tools/SoundFiles.cpp)
    if(MSVC)
        target_sources(cyalc PRIVATE tools/cyalc.manifest)
    endif()
    cyal_options(cyalc)
    target_link_libraries(cyalc PRIVATE CyAL)
    if(CYAL_NATIVE)
        target_link_libraries(cyalc PRIVATE CyALNative)
        target_compile_definitions(cyalc PRIVATE CYAL_NATIVE)
    endif()
    install(TARGETS cyalc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

install(TARGETS CyAL EXPORT CyALTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
# The package plays programs and modules. The part that needs LLVM stays with the tool.
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} PATTERN Native.h EXCLUDE)
install(EXPORT CyALTargets NAMESPACE CyAL:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyAL)
configure_package_config_file(cmake/CyALConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/CyALConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyAL)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/CyALConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion)
# A compiled module contains code of both.
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/CyAL)
install(DIRECTORY Documentation DESTINATION ${CMAKE_INSTALL_DATADIR}/CyAL
        COMPONENT Documentation OPTIONAL)
if(CYAL_NATIVE)
    install(FILES ${CYAL_CYDSP}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/CyAL
        RENAME LICENSE-CyDSP)
endif()
# Headers for applications that also use another library.
install(DIRECTORY adapters/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/cyal/adapters)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/CyALConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/CyALConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/CyAL)

if(CYAL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
