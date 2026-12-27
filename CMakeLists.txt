# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

cmake_minimum_required(VERSION 3.21)
project(
    aegir-genie
    VERSION 0.4.0
    DESCRIPTION
        "GENIE neutrino event generation plugin for the aegir simulation framework"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Dependencies (from the default pixi environment)
# 0.6: snake_case field names (SHiP::MCParticle::pdg_code, mother_id).
find_package(SHiPDataModel 0.6 REQUIRED)
# Geometry service. 0.7: the Geant4 part (Geant4Geometry, G4RayScanner,
# SHiP::geometry_thread()) is the G4 component, shared with aegir's
# geant4_module in the full in-process chain. The GeoModel component is for
# the analyzer test, which builds its worlds in memory.
find_package(
    SHiPGeometryService
    0.7...<0.8
    CONFIG
    REQUIRED
    COMPONENTS G4 GeoModel
)
# The geometry analyzer navigates the converted Geant4 geometry itself.
find_package(Geant4 11.3 CONFIG REQUIRED)

find_package(phlex 0.4.1 REQUIRED)
# phlex does not call find_dependency(spdlog); genie_source logs with it.
find_package(spdlog REQUIRED)
# aegir::source_helper: the shared generator-source helper
# (aegir/mc_particle_source.hpp), declared in SHiP::aegir since 0.5.
find_package(aegir CONFIG REQUIRED)
find_package(
    ROOT
    6.40
    REQUIRED
    COMPONENTS
        Core
        RIO
        Tree
        Hist
        MathCore
        MathMore
        Matrix
        Physics
        GenVector
        EG
        Geom
        ROOTNTuple
)

find_package(SHiPRandom 0.4 REQUIRED)

# ── GENIE ────────────────────────────────────────────────────────────────────
# GENIE has no CMake config; create an imported target from genie-config
# (mirroring aegir's pythia8-config pattern). By default genie-config is
# located on PATH (the pixi environment); pass -DGENIE_PREFIX=<prefix> to
# use an out-of-environment GENIE installation instead.
if(NOT GENIE_PREFIX)
    find_program(GENIE_CONFIG genie-config REQUIRED)
    get_filename_component(GENIE_BINDIR ${GENIE_CONFIG} DIRECTORY)
    get_filename_component(GENIE_PREFIX ${GENIE_BINDIR} DIRECTORY)
else()
    find_program(
        GENIE_CONFIG
        genie-config
        PATHS ${GENIE_PREFIX}/bin
        NO_DEFAULT_PATH
        REQUIRED
    )
endif()

# genie-config needs $GENIE (the runtime/config area, share/genie in the
# conda package) to resolve its Make.config; derive it from the prefix.
if(DEFINED ENV{GENIE})
    set(GENIE_ENV_DIR $ENV{GENIE})
else()
    set(GENIE_ENV_DIR ${GENIE_PREFIX}/share/genie)
endif()

execute_process(
    COMMAND
        ${CMAKE_COMMAND} -E env GENIE=${GENIE_ENV_DIR} ${GENIE_CONFIG} --libs
    OUTPUT_VARIABLE GENIE_CONFIG_LIBS
    OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY
)
if(NOT GENIE_CONFIG_LIBS MATCHES "-lGFwEG")
    message(
        FATAL_ERROR
        "genie-config --libs returned '${GENIE_CONFIG_LIBS}', which does not "
        "look like a GENIE installation (is \$GENIE usable?)"
    )
endif()

# Parse "-L<dir> -lA -lB ..." into absolute library paths: GENIE's shared
# libraries record no DT_NEEDED entries at all, so make every dependency
# explicit rather than trusting the link line to resolve transitively.
separate_arguments(GENIE_CONFIG_LIBS)
set(GENIE_LIBDIR "")
set(GENIE_LIBRARIES "")
foreach(arg IN LISTS GENIE_CONFIG_LIBS)
    if(arg MATCHES "^-L(.+)")
        set(GENIE_LIBDIR ${CMAKE_MATCH_1})
    elseif(arg MATCHES "^-l(.+)")
        list(APPEND GENIE_LIBRARIES ${CMAKE_MATCH_1})
    endif()
endforeach()
if(NOT GENIE_LIBDIR OR NOT EXISTS "${GENIE_LIBDIR}")
    message(
        FATAL_ERROR
        "genie-config --libs reported library directory '${GENIE_LIBDIR}', which does not exist"
    )
endif()

set(GENIE_LIBRARY_FILES "")
foreach(lib IN LISTS GENIE_LIBRARIES)
    set(lib_file "${GENIE_LIBDIR}/lib${lib}${CMAKE_SHARED_LIBRARY_SUFFIX}")
    if(NOT EXISTS "${lib_file}")
        message(FATAL_ERROR "GENIE library not found: ${lib_file}")
    endif()
    list(APPEND GENIE_LIBRARY_FILES ${lib_file})
endforeach()

# GENIE's public headers (Messenger.h) include log4cpp headers; only
# include/GENIE and the log4cpp include dir go on the include path — never
# ${GENIE_PREFIX}/include wholesale, which would also expose whatever ROOT
# headers live in that prefix.
find_path(LOG4CPP_INCLUDE_DIR log4cpp/Category.hh REQUIRED)

# GENIE's underlinked libraries need these resolved at link time; take them
# from the same prefix as GENIE so they match its build exactly.
foreach(
    dep
    log4cpp
    xml2
    LHAPDF
    EGPythia6
    Pythia6
    gsl
    gslcblas
)
    find_library(
        GENIE_DEP_${dep}
        ${dep}
        PATHS ${GENIE_PREFIX}/lib
        NO_DEFAULT_PATH
        REQUIRED
    )
    list(APPEND GENIE_DEP_LIBRARIES ${GENIE_DEP_${dep}})
endforeach()

add_library(GENIE::GENIE INTERFACE IMPORTED)
target_include_directories(
    GENIE::GENIE
    INTERFACE ${GENIE_PREFIX}/include/GENIE ${LOG4CPP_INCLUDE_DIR}
)
# --no-as-needed: conda's default LDFLAGS include --as-needed, which prunes
# GENIE libraries the consumer does not reference directly — but GENIE's
# underlinked libraries resolve their own symbols through whatever the
# consumer loaded, so the full set must stay in DT_NEEDED.
# Apple's linker has no --push-state/--no-as-needed; its counterpart of
# --as-needed is -dead_strip_dylibs (in conda-forge's LDFLAGS), so drop that
# from this project's link flags instead, executables (gevgen_ship) included.
if(APPLE)
    set(_genie_keep_needed_begin "")
    set(_genie_keep_needed_end "")
    foreach(
        flags
        CMAKE_SHARED_LINKER_FLAGS
        CMAKE_MODULE_LINKER_FLAGS
        CMAKE_EXE_LINKER_FLAGS
    )
        string(REPLACE "-Wl,-dead_strip_dylibs" "" ${flags} "${${flags}}")
    endforeach()
else()
    set(_genie_keep_needed_begin -Wl,--push-state,--no-as-needed)
    set(_genie_keep_needed_end -Wl,--pop-state)
endif()
target_link_libraries(
    GENIE::GENIE
    INTERFACE
        ${_genie_keep_needed_begin}
        ${GENIE_LIBRARY_FILES}
        ${GENIE_DEP_LIBRARIES}
        ${_genie_keep_needed_end}
        ROOT::Core
        ROOT::RIO
        ROOT::Tree
        ROOT::Hist
        ROOT::MathCore
        ROOT::MathMore
        ROOT::Matrix
        ROOT::Physics
        ROOT::GenVector
        ROOT::EG
        ROOT::Geom
)

# ── targets ──────────────────────────────────────────────────────────────────

# Shared driver code (flux driver + GMCJDriver assembly), compiled once and
# reused by the plugin, the app and the test. PIC because genie_source is a
# MODULE library (PIC objects link fine into the executables too).
add_library(
    aegir_genie_core
    OBJECT
    src/genie_driver_setup.cpp
    src/flux_driver.cpp
    src/geom_analyzer.cpp
)
set_target_properties(aegir_genie_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(
    aegir_genie_core
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(
    aegir_genie_core
    PUBLIC
        ROOT::ROOTNTuple
        GENIE::GENIE
        SHiP::GeometryServiceG4
        ${Geant4_LIBRARIES}
        SHiP::Random
)

# Phlex plugin: the embedded GENIE event generator source.
add_library(genie_source MODULE src/genie_source.cpp)
target_link_libraries(
    genie_source
    PRIVATE phlex::module aegir::source_helper aegir_genie_core spdlog::spdlog
)

# Standalone generator app: same driver assembly as the plugin, native GHEP
# output for the gntpc/genie_reader_source validation path. No phlex.
add_executable(gevgen_ship src/gevgen_ship.cpp)
target_link_libraries(gevgen_ship PRIVATE aegir_genie_core)

# Standalone flux-driver test: no phlex, no GMCJDriver, no splines — this
# runs today (see tests/flux_driver_test.cpp).
add_executable(flux_driver_test tests/flux_driver_test.cpp)
target_link_libraries(flux_driver_test PRIVATE aegir_genie_core)

# Standalone geometry-analyzer test: builds a small GeoModel geometry
# in-process; needs the PDG library ($GENIE) but no splines.
add_executable(geom_analyzer_test tests/geom_analyzer_test.cpp)
target_link_libraries(
    geom_analyzer_test
    PRIVATE aegir_genie_core SHiP::GeometryServiceGeoModel
)

# Standalone spline-tune sniffing test: pure file parsing, no GENIE
# initialization.
add_executable(spline_tune_test tests/spline_tune_test.cpp)
target_link_libraries(spline_tune_test PRIVATE aegir_genie_core)

# Install
include(GNUInstallDirs)
install(TARGETS genie_source LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(TARGETS gevgen_ship RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY workflows/ DESTINATION share/aegir-genie/workflows)

# Tests
enable_testing()
add_test(
    NAME flux_driver
    COMMAND
        flux_driver_test
        ${CMAKE_CURRENT_BINARY_DIR}/flux_driver_test_synthetic.root
)
add_test(NAME geom_analyzer COMMAND geom_analyzer_test)
add_test(NAME spline_tune COMMAND spline_tune_test)
# Every workflow renders against the installed aegir's workflow library, with
# aegir's field and geometry under `resources`. No test runs the workflows.
add_test(
    NAME render_workflows
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/render_workflows.sh
)
