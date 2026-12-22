cmake_minimum_required(VERSION 3.16)

set(CMAKE_VERBOSE_MAKEFILE ON)

# On UWP, build as a GUI app (no console) so it can run as a packaged app.
# On Desktop Windows and other platforms, keep it as a console app.
if (CMAKE_SYSTEM_NAME STREQUAL "WindowsStore")
    add_executable(dream_pico_port_test WIN32 test.cpp)
else()
    add_executable(dream_pico_port_test test.cpp)
endif()
target_link_libraries(dream_pico_port_test
  PRIVATE
    dream_pico_port_api
)

target_include_directories(dream_pico_port_test
  PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>/../Common"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/hal/Usb>"
    "${PROJECT_SOURCE_DIR}/inc")

install(
    TARGETS
        dream_pico_port_test
    EXPORT
        dream_pico_port_api
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Development
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Development
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Development
)
if((BUILD_SHARED_LIBS) AND (CMAKE_SYSTEM_NAME STREQUAL "Windows"))
    set_target_properties(dream_pico_port_api
        PROPERTIES
            VS_DEBUGGER_ENVIRONMENT
            "PATH=${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}"
    )

    install(
        FILES
            "$<TARGET_PDB_FILE:dream_pico_port_api>"
        DESTINATION
            "${CMAKE_INSTALL_BINDIR}"
        COMPONENT Development
        OPTIONAL
    )
endif()

if (DREAMPICOPORT_WITH_LIBUSB)
    find_package(Threads REQUIRED)
    add_library(dream_pico_port_fake SHARED
        fake_device.cpp
        ../src/DppDeviceImp.cpp
        ../src/DreamPicoPortApi.cpp
        ../src/DreamPicoPortApiC.cpp
    )
    target_compile_features(dream_pico_port_fake PRIVATE cxx_std_17)
    target_compile_definitions(dream_pico_port_fake PRIVATE WIN32_DREAM_PICO_PORT_EXPORTS)
    target_include_directories(dream_pico_port_fake PRIVATE
        ../src ${DREAMPICOPORT_LIBUSB_INCLUDE_DIRS})
    target_link_libraries(dream_pico_port_fake PRIVATE
        Threads::Threads ${DREAMPICOPORT_LIBUSB_LIBRARIES})

    add_executable(dream_pico_port_c_test
        test_c.c
        test_c_threads.cpp
        fake_device.cpp
        ../src/DppDeviceImp.cpp
        ../src/DreamPicoPortApi.cpp
        ../src/DreamPicoPortApiC.cpp
    )
    target_compile_features(dream_pico_port_c_test PRIVATE cxx_std_17)
    target_include_directories(dream_pico_port_c_test PRIVATE
        ../src ${DREAMPICOPORT_LIBUSB_INCLUDE_DIRS})
    target_link_libraries(dream_pico_port_c_test PRIVATE
        Threads::Threads ${DREAMPICOPORT_LIBUSB_LIBRARIES})
    add_test(NAME dream_pico_port_c_test COMMAND dream_pico_port_c_test)

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/python/tests/test_dreampicoport.py")
        add_test(NAME dream_pico_port_python_test
            COMMAND ${CMAKE_COMMAND} -E env
                "DPP_TEST_LIBRARY=$<TARGET_FILE:dream_pico_port_fake>"
                "PYTHONPATH=${PROJECT_SOURCE_DIR}/python"
                ${Python3_EXECUTABLE} -m unittest discover -v -s "${PROJECT_SOURCE_DIR}/python/tests" -p test_dreampicoport.py)
        set_tests_properties(dream_pico_port_python_test PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    endif()

    find_program(DREAMPICOPORT_DOTNET dotnet)
    if(DREAMPICOPORT_DOTNET AND EXISTS "${PROJECT_SOURCE_DIR}/csharp/DreamPicoPort.Tests/DreamPicoPort.Tests.csproj")
        add_test(NAME dream_pico_port_csharp_test
            COMMAND ${CMAKE_COMMAND} -E env
                "DPP_TEST_LIBRARY=$<TARGET_FILE:dream_pico_port_fake>"
                ${DREAMPICOPORT_DOTNET} run --configuration Release
                    --project "${PROJECT_SOURCE_DIR}/csharp/DreamPicoPort.Tests/DreamPicoPort.Tests.csproj")
    endif()

    find_program(DREAMPICOPORT_CARGO cargo)
    if(DREAMPICOPORT_CARGO AND EXISTS "${PROJECT_SOURCE_DIR}/rust/Cargo.toml")
        add_test(NAME dream_pico_port_rust_test
            COMMAND ${CMAKE_COMMAND} -E env
                "DPP_TEST_LIBRARY=$<TARGET_FILE:dream_pico_port_fake>"
                ${DREAMPICOPORT_CARGO} test
                    --manifest-path "${PROJECT_SOURCE_DIR}/rust/Cargo.toml"
                    --locked)
        set_tests_properties(dream_pico_port_rust_test PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    endif()
endif()

add_executable(dream_pico_port_c_link_test test_c_link.c)
target_link_libraries(dream_pico_port_c_link_test PRIVATE dream_pico_port_api)
add_test(NAME dream_pico_port_c_link_test COMMAND dream_pico_port_c_link_test)
