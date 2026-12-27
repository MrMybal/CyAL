add_executable(CyALTests
    AnalyzerTests.cpp
    DocumentTests.cpp
    EditTests.cpp
    Engines.cpp
    EventTests.cpp
    ExampleTests.cpp
    FunctionTests.cpp
    ImportTests.cpp
    InspectionTests.cpp
    InstrumentTests.cpp
    Main.cpp
    MathTests.cpp
    NoteTests.cpp
    PlayerEventTests.cpp
    PlayerTests.cpp
    RealTimeTests.cpp
    RenderTests.cpp
    ResourceTests.cpp
    RobustnessTests.cpp
    RouterTests.cpp
    SettingTests.cpp
    SignalTests.cpp
    SoundFileTests.cpp
    SyntaxTests.cpp
    WordTests.cpp
    ${PROJECT_SOURCE_DIR}/tools/SoundFiles.cpp)
cyal_options(CyALTests)
target_link_libraries(CyALTests PRIVATE CyAL)
# The syntax suite checks the internal tree.
target_include_directories(CyALTests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tools)
target_compile_definitions(CyALTests PRIVATE CYAL_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
set(suites Syntax Analyzer Inspection Render Signal Setting Function Integer Loop Math Import Fix Words
    Example Document Edit Events Notes Resources SoundFiles Song Router Player RealTime Robustness)
if(CYAL_NATIVE)
    # The voice written in C++, for comparison. The headers of CyDSP are enough.
    add_library(CyDSPWitness INTERFACE)
    target_include_directories(CyDSPWitness SYSTEM INTERFACE ${CYAL_CYDSP}/include
        ${CYAL_CYDSP}/examples)
    target_link_libraries(CyALTests PRIVATE CyALNative CyDSPWitness)
    target_compile_definitions(CyALTests PRIVATE CYAL_NATIVE
        CYAL_LLVM_FOLDER="${CYAL_LLVM}/bin" CYAL_CYDSP_VERSION="${CYAL_CYDSP_VERSION}")
    add_executable(CyALMeasure Measure.cpp)
    cyal_options(CyALMeasure)
    target_link_libraries(CyALMeasure PRIVATE CyALNative CyDSPWitness)
    target_compile_definitions(CyALMeasure PRIVATE CYAL_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
    add_test(NAME Measure COMMAND CyALMeasure --check)
    target_sources(CyALTests PRIVATE LanguageTests.cpp NativeTests.cpp RandomTests.cpp
        VoiceTests.cpp)
    list(APPEND suites Instrument Language Native Random1 Random2 Random3 Random4 Voice)
endif()
if(CYAL_NATIVE AND CYAL_BUILD_TOOLS)
    # A host written in C, which knows the header of the modules and nothing else of CyAL.
    if(NOT CMAKE_C_COMPILER AND NOT CMAKE_GENERATOR MATCHES "Visual Studio")
        set(CMAKE_C_COMPILER ${CMAKE_CXX_COMPILER}) # cl and clang-cl compile both languages.
    endif()
    enable_language(C)
    add_executable(CyALClient client/client.c)
    target_include_directories(CyALClient PRIVATE ${PROJECT_SOURCE_DIR}/include/cyal)
    add_test(NAME Module COMMAND ${CMAKE_COMMAND}
        -DTOOL=$<TARGET_FILE:cyalc> -DCLIENT=$<TARGET_FILE:CyALClient> -DSOURCE=${PROJECT_SOURCE_DIR}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/module -P ${CMAKE_CURRENT_SOURCE_DIR}/Module.cmake)
endif()
if(CYAL_NATIVE AND CYAL_BUILD_TOOLS)
    # The tool compiles for the tests, and this one fails in every way.
    add_executable(CyALFaultyCompiler faulty/compiler.cpp)
    target_compile_features(CyALFaultyCompiler PRIVATE cxx_std_20)
    add_executable(CyALDyingHost faulty/host.cpp)
    cyal_options(CyALDyingHost)
    target_link_libraries(CyALDyingHost PRIVATE CyAL)
    add_dependencies(CyALTests cyalc CyALFaultyCompiler CyALDyingHost)
    target_sources(CyALTests PRIVATE BuilderTests.cpp)
    target_compile_definitions(CyALTests PRIVATE CYAL_TOOL="$<TARGET_FILE:cyalc>"
        CYAL_FAULTY="$<TARGET_FILE:CyALFaultyCompiler>"
        CYAL_DYING_HOST="$<TARGET_FILE:CyALDyingHost>")
    list(APPEND suites Builder Cache)
    # A whole host, which is also the example to follow.
    add_executable(CyALLiveEdit ${PROJECT_SOURCE_DIR}/examples/LiveEdit.cpp)
    cyal_options(CyALLiveEdit)
    target_link_libraries(CyALLiveEdit PRIVATE CyAL)
    add_dependencies(CyALLiveEdit cyalc)
    add_test(NAME LiveEdit COMMAND CyALLiveEdit $<TARGET_FILE:cyalc>
        ${CMAKE_CURRENT_BINARY_DIR}/live-cache)
    add_executable(CyALMeasureLive MeasureLive.cpp)
    cyal_options(CyALMeasureLive)
    target_link_libraries(CyALMeasureLive PRIVATE CyALNative)
    target_compile_definitions(CyALMeasureLive PRIVATE CYAL_TOOL="$<TARGET_FILE:cyalc>"
        CYAL_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
    add_dependencies(CyALMeasureLive cyalc)
    add_test(NAME MeasureLive COMMAND CyALMeasureLive --check)
endif()
if(CYAL_NATIVE)
    # Keyboards, a surface and an application, simulated: the example of a host of controllers.
    add_executable(CyALSharedKeyboard ${PROJECT_SOURCE_DIR}/examples/SharedKeyboard.cpp)
    cyal_options(CyALSharedKeyboard)
    target_link_libraries(CyALSharedKeyboard PRIVATE CyAL)
    add_test(NAME SharedKeyboard COMMAND CyALSharedKeyboard
        ${PROJECT_SOURCE_DIR}/examples/StudioKeys.cyal ${CMAKE_CURRENT_BINARY_DIR}/keys.wav)
endif()
if(CYAL_NATIVE AND CYAL_CYAUDIOCORE_SOURCE)
    # The adapter, with the real services of CyAudioCore and without any device.
    set(CYAUDIOCORE_CYDSP_SOURCE_DIR "${CYAL_CYDSP}" CACHE PATH "" FORCE)
    foreach(part IN ITEMS DEVICES FILES SOURCES PLUGINS)
        set(CYAUDIOCORE_BUILD_${part} OFF CACHE BOOL "" FORCE)
    endforeach()
    add_subdirectory("${CYAL_CYAUDIOCORE_SOURCE}" "${PROJECT_BINARY_DIR}/cyaudiocore" EXCLUDE_FROM_ALL)
    add_executable(CyALAdapterTests cyaudiocore/AdapterTests.cpp Main.cpp)
    cyal_options(CyALAdapterTests)
    target_include_directories(CyALAdapterTests PRIVATE ${PROJECT_SOURCE_DIR}/adapters
        ${PROJECT_SOURCE_DIR}/src .)
    target_link_libraries(CyALAdapterTests PRIVATE CyALNative CyAudioCore::Core)
    target_compile_definitions(CyALAdapterTests PRIVATE
        CYAL_EXAMPLES="${PROJECT_SOURCE_DIR}/examples")
    add_test(NAME CyAudioCore COMMAND CyALAdapterTests CyAudioCore)
endif()
# The long suites, one test at a time: they run beside each other.
function(add_each_test suite file)
    list(FIND suites ${suite} place)
    if(place EQUAL -1)
        return()
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(STRINGS ${file} lines REGEX "^(TEST\\(${suite}, |#ifdef CYAL_NATIVE|#endif)")
    set(present TRUE)
    foreach(line IN LISTS lines)
        if(line MATCHES "^#")
            set(present ${CYAL_NATIVE})
            if(line STREQUAL "#endif")
                set(present TRUE)
            endif()
            continue()
        endif()
        if(NOT present)
            continue()
        endif()
        string(REGEX REPLACE "^TEST\\([A-Za-z0-9]+, ([A-Za-z0-9]+)\\).*" "\\1" name "${line}")
        add_test(NAME ${suite}.${name} COMMAND CyALTests ${suite} ${name})
    endforeach()
    list(REMOVE_ITEM suites ${suite})
    set(suites "${suites}" PARENT_SCOPE)
endfunction()
add_each_test(Builder BuilderTests.cpp)
add_each_test(Cache BuilderTests.cpp)
add_each_test(Example ExampleTests.cpp)
add_each_test(Import ImportTests.cpp)
add_each_test(Language LanguageTests.cpp)
add_each_test(Native NativeTests.cpp)
add_each_test(Notes NoteTests.cpp)
add_each_test(Setting SettingTests.cpp)
add_each_test(Signal SignalTests.cpp)
foreach(suite IN LISTS suites)
    add_test(NAME ${suite} COMMAND CyALTests ${suite})
endforeach()

if(CYAL_BUILD_TOOLS)
    add_test(NAME Tool COMMAND ${CMAKE_COMMAND}
        -DTOOL=$<TARGET_FILE:cyalc> -DSOURCE=${PROJECT_SOURCE_DIR} -DNATIVE=${CYAL_NATIVE}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/tool -P ${CMAKE_CURRENT_SOURCE_DIR}/Tool.cmake)
endif()
# An installed copy, found by a separate project that knows nothing of this build.
add_test(NAME Consumer COMMAND ${CMAKE_COMMAND}
    -DBUILD=${PROJECT_BINARY_DIR} -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/consumer
    -DWORK=${CMAKE_CURRENT_BINARY_DIR}/consumer -DCONFIG=$<CONFIG>
    -DGENERATOR=${CMAKE_GENERATOR} -DPLATFORM=${CMAKE_GENERATOR_PLATFORM}
    -DTOOLSET=${CMAKE_GENERATOR_TOOLSET} -DCOMPILER=${CMAKE_CXX_COMPILER}
    -DASAN=${CYAL_SANITIZE_ADDRESS} -DEXAMPLE=${PROJECT_SOURCE_DIR}/examples/Trim.cyal
    -P ${CMAKE_CURRENT_SOURCE_DIR}/Consumer.cmake)

if(CYAL_SANITIZE_ADDRESS AND MSVC)
    # The runtime library of the sanitizer is next to the compiler.
    cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH compiler_folder)
    get_property(tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${tests} PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${compiler_folder}")
endif()
