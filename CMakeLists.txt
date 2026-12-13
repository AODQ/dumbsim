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
	${CMAKE_SOURCE_DIR}/logic/*.hpp
	${CMAKE_SOURCE_DIR}/logic/*.cpp
)

add_custom_command(
	OUTPUT ${CMAKE_BINARY_DIR}/line-length.stamp
	COMMAND line-length 80 3 ${line-length-sources}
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
# srat's own checks, SRAT_ASSERT among them, only in debug builds
target_compile_definitions(
	srat
	PUBLIC
	SRAT_DEBUG_IMPL=$<IF:$<CONFIG:Debug>,1,0>
)

# ------------------------------------------------------------------------------
# -- crime-sim logic, decisions made only through the interface in logic/api
# ------------------------------------------------------------------------------
# its include path holds logic/ and srat alone, so the simulation can't even
#   be found from here; see docs/core-logic.md

add_library(
	crime-sim-logic
	STATIC
	logic/api/api.cpp
	logic/api/character-name.cpp
	logic/police/police-case.cpp
	logic/police/police-work.cpp
	logic/police/police-persona.cpp
	logic/admin/admin.cpp
)
target_include_directories(
	crime-sim-logic
	PUBLIC
	logic
)
target_link_libraries(
	crime-sim-logic
	PUBLIC
	srat
	PRIVATE
	crime-sim-flags
)
target_compile_options(
	crime-sim-logic
	PUBLIC
	# disable fused multiply-add to support deterministic simulation
	-ffp-contract=off
)

# -- and a check that nothing in it includes past the interface, every build
add_executable(
	boundary-check
	tools/boundary-check/main.cpp
)
file(
	GLOB_RECURSE logic-sources
	CONFIGURE_DEPENDS
	${CMAKE_SOURCE_DIR}/logic/*.hpp
	${CMAKE_SOURCE_DIR}/logic/*.cpp
)
add_custom_command(
	OUTPUT ${CMAKE_BINARY_DIR}/boundary-check.stamp
	COMMAND boundary-check ${logic-sources}
	COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_BINARY_DIR}/boundary-check.stamp
	DEPENDS boundary-check ${logic-sources}
	COMMENT "Checking the core logic boundary"
	VERBATIM
)
add_custom_target(
	boundary-check-run
	ALL
	DEPENDS ${CMAKE_BINARY_DIR}/boundary-check.stamp
)
add_dependencies(crime-sim-logic boundary-check-run)

# ------------------------------------------------------------------------------
# -- crime-sim core
# ------------------------------------------------------------------------------

add_library(
	crime-sim-core
	STATIC
	src/sim/zone.cpp
	src/sim/address.cpp
	src/sim/path.cpp
	src/sim/character.cpp
	src/sim/executor.cpp
	src/sim/schedule.cpp
	src/sim/character-watch.cpp
	src/sim/comms.cpp
	src/sim/zone-region.cpp
	src/sim/character-action.cpp
	src/sim/character-agenda.cpp
	src/sim/character-perception.cpp
	src/sim/speech.cpp
	src/sim/character-speech.cpp
	src/sim/conversation.cpp
	src/sim/character-conversation.cpp
	src/sim/character-argument.cpp
	src/sim/character-communication.cpp
	src/sim/character-casing.cpp
	src/sim/character-burglary.cpp
	src/sim/character-crime.cpp
	src/sim/character-crime-talk.cpp
	src/sim/crime.cpp
	src/sim/crime-investigation.cpp
	src/sim/crime-plan.cpp
	src/sim/crime-log.cpp
	src/sim/police.cpp
	src/sim/city-hall.cpp
	src/sim/character-police.cpp
	src/sim/door.cpp
	src/sim/parcel.cpp
	src/sim/delivery.cpp
	src/sim/character-delivery.cpp
	src/sim/public-hours.cpp
	src/sim/house.cpp
	src/sim/house-belief.cpp
	src/sim/character-cult.cpp
	src/sim/character-demeanour.cpp
	src/sim/character-glance.cpp
	src/sim/character-errand.cpp
	src/sim/character-facing.cpp
	src/sim/conversation-space.cpp
	src/sim/faith.cpp
	src/sim/household.cpp
	src/sim/person.cpp
	src/sim/character-romance.cpp
	src/sim/character-contacts.cpp
	src/sim/lore.cpp
	src/sim/social-genesis.cpp
	src/sim/bond.cpp
	src/sim/workplace.cpp
	src/sim/computer.cpp
	src/sim/footage.cpp
	src/sim/world-site.cpp
	src/sim/character-mood.cpp
	src/sim/character-question.cpp
	src/sim/character-stalk.cpp
	src/sim/character-routine.cpp
	src/sim/character-appearance.cpp
	src/sim/character-traits.cpp
	src/sim/character-name.cpp
	src/sim/memory-persona.cpp
	src/sim/memory-event.cpp
	src/sim/memory-report.cpp
	src/sim/memory-tie.cpp
	src/sim/memory-bond.cpp
	src/sim/memory-whereabouts.cpp
	src/sim/character-personality.cpp
	src/sim/match.cpp
	src/sim/character-appointment.cpp
	src/sim/character-hearing.cpp
	src/sim/character-intoxication.cpp
	src/sim/character-gossip.cpp
	src/sim/character-outing.cpp
	src/sim/venue.cpp
	src/sim/crosswalk.cpp
	src/sim/vehicle.cpp
	src/sim/transit-line.cpp
	src/sim/transit-dispatch.cpp
	src/sim/transit-trip.cpp
	src/sim/traffic.cpp
	src/sim/character-transit.cpp
	src/sim/character-memory.cpp
	src/sim/character-household.cpp
	src/sim/character-inventory.cpp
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
	crime-sim-logic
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
# -- crime-sim city, plans of generated towns as plain data
# ------------------------------------------------------------------------------

add_library(
	crime-sim-city
	STATIC
	src/city/city-field.cpp
	src/city/city-road.cpp
	src/city/city-lot.cpp
	src/city/city-building.cpp
	src/city/city-template.cpp
	src/city/city-template-work.cpp
	src/city/city-template-public.cpp
	src/city/city-program.cpp
	src/city/city-plan.cpp
)
target_link_libraries(
	crime-sim-city
	PUBLIC
	crime-sim-core
	PRIVATE
	crime-sim-flags
)

# ------------------------------------------------------------------------------
# -- crime-sim scenario, hand-built worlds for tests and the app
# ------------------------------------------------------------------------------

add_library(
	crime-sim-scenario
	STATIC
	src/scenario/scenario.cpp
	src/scenario/scenario-city.cpp
)
target_link_libraries(
	crime-sim-scenario
	PUBLIC
	crime-sim-core
	crime-sim-city
	crime-sim-shim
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
	src/render/characters.cpp
	src/render/transit.cpp
	src/render/vehicle.cpp
	src/render/memory-text.cpp
	src/render/lore-text.cpp
	src/render/milestone.cpp
	src/render/speech-text.cpp
	src/render/activity-text.cpp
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
	add_library(
		crime-sim-viewport
		STATIC
		src/viewport/viewport.cpp
	)
	target_include_directories(
		crime-sim-viewport
		PUBLIC
		src
	)
	target_link_libraries(
		crime-sim-viewport
		PUBLIC glad crime-sim-imgui srat
		PRIVATE crime-sim-flags
	)

	add_executable(
		crime-sim
		src/app/main.cpp
		src/app/app.cpp
		src/app/play.cpp
		src/app/stats.cpp
		src/app/city-lab.cpp
		src/app/police-panel.cpp
		src/app/police-board.cpp
	)
	target_link_libraries(
		crime-sim
		PRIVATE
		crime-sim-render
		crime-sim-scenario
		crime-sim-viewport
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
		tests/test-core-enum.cpp
		tests/test-core-multi-vector.cpp
		tests/test-core-post-log.cpp
		tests/test-sampler.cpp
		tests/test-zone.cpp
		tests/test-perf.cpp
		tests/test-public-hours.cpp
		tests/test-path.cpp
		tests/test-path-road.cpp
		tests/test-world-path.cpp
		tests/test-character.cpp
		tests/test-character-name.cpp
		tests/test-executor.cpp
		tests/test-schedule.cpp
		tests/test-determinism.cpp
		tests/test-render-cells.cpp
		tests/test-render-characters.cpp
		tests/test-render-memory-text.cpp
		tests/test-render-milestone.cpp
		tests/test-render-activity-text.cpp
		tests/test-comms.cpp
		tests/test-calendar.cpp
		tests/test-zone-region.cpp
		tests/test-character-agenda.cpp
		tests/test-scenario-plaza.cpp
		tests/test-character-perception.cpp
		tests/test-speech.cpp
		tests/test-conversation.cpp
		tests/test-character-conversation.cpp
		tests/test-character-communication.cpp
		tests/test-character-facing.cpp
		tests/test-character-reroute.cpp
		tests/test-conversation-space.cpp
		tests/test-house.cpp
		tests/test-house-belief.cpp
		tests/test-household.cpp
		tests/test-character-routine.cpp
		tests/test-memory-persona.cpp
		tests/test-memory-event.cpp
		tests/test-memory-report.cpp
		tests/test-memory-tie.cpp
		tests/test-bond.cpp
		tests/test-social-genesis.cpp
		tests/test-character-contacts.cpp
		tests/test-character-romance.cpp
		tests/test-lore.cpp
		tests/test-character-personality.cpp
		tests/test-match.cpp
		tests/test-character-appointment.cpp
		tests/test-character-crime.cpp
		tests/test-character-cult.cpp
		tests/test-character-demeanour.cpp
		tests/test-character-errand.cpp
		tests/test-character-hearing.cpp
		tests/test-character-traits.cpp
		tests/test-character-mood.cpp
		tests/test-character-intoxication.cpp
		tests/test-character-question.cpp
		tests/test-character-watch.cpp
		tests/test-character-gossip.cpp
		tests/test-character-outing.cpp
		tests/test-venue.cpp
		tests/test-transit.cpp
		tests/test-traffic.cpp
		tests/test-delivery.cpp
		tests/test-crime-plan.cpp
		tests/test-police.cpp
		tests/test-character-memory.cpp
		tests/test-computer.cpp
		tests/test-footage.cpp
		tests/test-world-site.cpp
		tests/test-scenario-town.cpp
		tests/test-scenario-build.cpp
		tests/test-scenario-medium.cpp
		tests/test-city.cpp
	)
	target_link_libraries(
		crime-sim-tests
		PRIVATE
		crime-sim-render
		crime-sim-scenario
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
	TARGETS srat crime-sim-logic crime-sim-core crime-sim-shim crime-sim-scenario crime-sim-render
	ARCHIVE DESTINATION lib
	LIBRARY DESTINATION lib
)
