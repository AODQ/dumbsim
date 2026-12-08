cmake_minimum_required(VERSION 3.28)
project(
	crime-sim
	LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CRIME_SIM_BUILD_APP "Build the SDL3 + ImGui debug app" ON)
option(CRIME_SIM_BUILD_TESTS "Build the doctest unit tests" ON)

include(cmake/dependencies.cmake)

# ------------------------------------------------------------------------------
# -- flags
# ------------------------------------------------------------------------------

add_library(crime-sim-flags INTERFACE)
target_compile_options(
	crime-sim-flags
	INTERFACE
	-Wall -Wextra -Wpedantic -Wshadow
)

# ------------------------------------------------------------------------------
# -- line length check, flags lines over 80 columns on every build
# ------------------------------------------------------------------------------

add_executable(
	line-length
	tools/line-length/main.cpp
)

file(
	GLOB_RECURSE line-length-sources
	CONFIGURE_DEPENDS
	${CMAKE_SOURCE_DIR}/src/*.hpp
	${CMAKE_SOURCE_DIR}/src/*.cpp
	${CMAKE_SOURCE_DIR}/tests/*.cpp
	${CMAKE_SOURCE_DIR}/tools/*.cpp
)

add_custom_command(
	OUTPUT ${CMAKE_BINARY_DIR}/line-length.stamp
	COMMAND line-length 80 4 ${line-length-sources}
	COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_BINARY_DIR}/line-length.stamp
	DEPENDS line-length ${line-length-sources}
	COMMENT "Checking line length"
	VERBATIM
)
add_custom_target(
	line-length-check
	ALL
	DEPENDS ${CMAKE_BINARY_DIR}/line-length.stamp
)

# ------------------------------------------------------------------------------
# -- srat (copied from ponder: core types, math, handles, allocators)
# ------------------------------------------------------------------------------

add_library(
	srat
	STATIC
	lib/srat/src/alloc-virtual-range.cpp
)
target_include_directories(
	srat
	SYSTEM PUBLIC
	lib/srat/include
)
target_compile_options(
	srat
	PUBLIC
	-mavx2 -mfma
)

# ------------------------------------------------------------------------------
# -- crime-sim core
# ------------------------------------------------------------------------------

add_library(
	crime-sim-core
	STATIC
	src/sim/zone.cpp
	src/sim/path.cpp
	src/sim/character.cpp
	src/sim/executor.cpp
	src/sim/schedule.cpp
	src/sim/scenario.cpp
	src/sim/comms.cpp
	src/sim/zone-region.cpp
	src/sim/character-agenda.cpp
)
target_include_directories(
	crime-sim-core
	PUBLIC
	src
)
target_link_libraries(
	crime-sim-core
	PUBLIC
	srat
	EnTT::EnTT
	PRIVATE
	crime-sim-taskflow
	crime-sim-flags
)
target_compile_options(
	crime-sim-core
	PUBLIC
	# disable fused multiply-add to support deterministic simulation
	-ffp-contract=off
)

# ------------------------------------------------------------------------------
# -- crime-sim shim, short-lived stand-ins for missing systems
# ------------------------------------------------------------------------------
# the core never links this, so real systems can't depend on a shim

add_library(
	crime-sim-shim
	STATIC
	src/shim/character-idle-region.cpp
)
target_link_libraries(
	crime-sim-shim
	PUBLIC
	crime-sim-core
	PRIVATE
	crime-sim-flags
)

# ------------------------------------------------------------------------------
# -- crime-sim render, simulation to visuals without any graphics api
# ------------------------------------------------------------------------------

add_library(
	crime-sim-render
	STATIC
	src/render/cells.cpp
)
target_link_libraries(
	crime-sim-render
	PUBLIC
	crime-sim-core
	PRIVATE
	crime-sim-flags
)

# ------------------------------------------------------------------------------
# -- app
# ------------------------------------------------------------------------------

if(CRIME_SIM_BUILD_APP)
	add_executable(
		crime-sim
		src/app/main.cpp
		src/app/app.cpp
	)
	target_link_libraries(
		crime-sim
		PRIVATE
		crime-sim-render
		crime-sim-shim
		crime-sim-imgui
		crime-sim-flags
	)
	install(
		TARGETS crime-sim
		RUNTIME DESTINATION bin
	)
endif()

# ------------------------------------------------------------------------------
# -- tests
# ------------------------------------------------------------------------------

if(CRIME_SIM_BUILD_TESTS)
	enable_testing()
	add_executable(
		crime-sim-tests
		tests/main.cpp
		tests/core-enum.cpp
		tests/core-multi-vector.cpp
		tests/sampler.cpp
		tests/zone.cpp
		tests/path.cpp
		tests/world-path.cpp
		tests/character.cpp
		tests/executor.cpp
		tests/schedule.cpp
		tests/determinism.cpp
		tests/render-cells.cpp
		tests/comms.cpp
		tests/calendar.cpp
		tests/zone-region.cpp
		tests/character-agenda.cpp
	)
	target_link_libraries(
		crime-sim-tests
		PRIVATE
		crime-sim-render
		crime-sim-shim
		doctest::doctest
		crime-sim-flags
	)
	add_test(
		NAME crime-sim-tests
		COMMAND crime-sim-tests
	)
	install(
		TARGETS crime-sim-tests
		RUNTIME DESTINATION bin
	)
endif()

# ------------------------------------------------------------------------------
# -- install
# ------------------------------------------------------------------------------

install(
	TARGETS srat crime-sim-core crime-sim-shim crime-sim-render
	ARCHIVE DESTINATION lib
	LIBRARY DESTINATION lib
)
