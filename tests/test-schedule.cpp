#include <sim/schedule.hpp>

#include <doctest/doctest.h>

#include <array>
#include <atomic>
#include <vector>

struct TestPosition { i32 value; };
struct TestVelocity { i32 value; };

static
auto test_dependencies(
	csim::Schedule const schedule,
	u32 const systemIndex
) -> std::vector<u32>
{
	srat::slice<u32 const> const dependencies = (
		csim::schedule_system_dependencies(schedule, systemIndex)
	);
	return std::vector<u32>(dependencies.begin(), dependencies.end());
}

// adds a system with the given sections that does nothing
static
auto test_system_add(
	csim::Schedule const schedule,
	std::vector<csim::ScheduleSection> const & sections
) -> u32
{
	return csim::schedule_system_add(
		schedule,
		csim::ScheduleSystemCreateInfo {
			.name = "test",
			.sections = { sections.data(), sections.size() },
			.fn = [](csim::ScheduleSystemContext const &) {},
		}
	);
}

// -----------------------------------------------------------------------------
// -- sections
// -----------------------------------------------------------------------------

TEST_CASE("schedule [section access conflicts]") {
	using enum csim::ScheduleSectionAccess;
	auto const conflicts = csim::schedule_section_access_conflicts;

	CHECK_FALSE(conflicts(Read, Read));
	CHECK_FALSE(conflicts(Append, Append));
	CHECK(conflicts(Read, Write));
	CHECK(conflicts(Write, Read));
	CHECK(conflicts(Write, Write));
	CHECK(conflicts(Read, Append));
	CHECK(conflicts(Append, Read));
	CHECK(conflicts(Write, Append));
	CHECK(conflicts(Append, Write));
}

TEST_CASE("schedule [sections of the same type share an id]") {
	csim::ScheduleSection const read = (
		csim::schedule_section_read<TestPosition>()
	);
	csim::ScheduleSection const write = (
		csim::schedule_section_write<TestPosition>()
	);
	csim::ScheduleSection const other = (
		csim::schedule_section_read<TestVelocity>()
	);
	CHECK(read.id == write.id);
	CHECK(read.id != other.id);
}

// -----------------------------------------------------------------------------
// -- dependencies
// -----------------------------------------------------------------------------

TEST_CASE("schedule [systems depend on earlier conflicting systems]") {
	// arrange
	csim::Schedule const schedule = csim::schedule_create();
	u32 const writePosition = (
		test_system_add(
			schedule,
			{ csim::schedule_section_write<TestPosition>() }
		)
	);
	u32 const readPosition = (
		test_system_add(
			schedule,
			{ csim::schedule_section_read<TestPosition>() }
		)
	);
	u32 const readVelocity = (
		test_system_add(
			schedule,
			{ csim::schedule_section_read<TestVelocity>() }
		)
	);
	u32 const writeVelocity = (
		test_system_add(
			schedule,
			{
				csim::schedule_section_read<TestPosition>(),
				csim::schedule_section_write<TestVelocity>(),
			}
		)
	);

	// check
	CHECK(csim::schedule_system_count(schedule) == 4u);
	CHECK(test_dependencies(schedule, writePosition).empty());
	CHECK(
		test_dependencies(schedule, readPosition)
		== std::vector<u32> { writePosition }
	);
	CHECK(test_dependencies(schedule, readVelocity).empty());
	CHECK(
		test_dependencies(schedule, writeVelocity)
		== std::vector<u32> { writePosition, readVelocity }
	);

	csim::schedule_destroy(schedule);
}

// -----------------------------------------------------------------------------
// -- run
// -----------------------------------------------------------------------------

TEST_CASE("schedule [serial run follows the order systems were added]") {
	// arrange
	csim::Schedule const schedule = csim::schedule_create();
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 4u, .minChunkSize = 1u }
		)
	);
	std::vector<u32> order;
	for (u32 index = 0u; index < 4u; ++index) {
		csim::schedule_system_add(
			schedule,
			csim::ScheduleSystemCreateInfo {
				.name = "test",
				.sections = {},
				.fn = [&order, index](csim::ScheduleSystemContext const &) {
					order.emplace_back(index);
				},
			}
		);
	}
	entt::registry registry;

	// act
	csim::schedule_run(
		csim::ScheduleRunInfo {
			.schedule = schedule,
			.executor = executor,
			.registry = registry,
			.timestamp = {},
			.runInParallel = false,
		}
	);

	// check
	CHECK(order == std::vector<u32> { 0u, 1u, 2u, 3u });

	csim::executor_destroy(executor);
	csim::schedule_destroy(schedule);
}

TEST_CASE("schedule [context carries the registry and timestamp]") {
	// arrange
	csim::Schedule const schedule = csim::schedule_create();
	csim::Executor const executor = (
		csim::executor_create(
			csim::ExecutorCreateInfo { .workerCount = 1u, .minChunkSize = 1u }
		)
	);
	entt::registry registry;
	entt::registry const * seenRegistry = nullptr;
	u64 seenTick = 0u;
	csim::schedule_system_add(
		schedule,
		csim::ScheduleSystemCreateInfo {
			.name = "test",
			.sections = {},
			.fn = [&](csim::ScheduleSystemContext const & context) {
				seenRegistry = &context.registry;
				seenTick = context.timestamp.tick;
			},
		}
	);

	// act
	csim::schedule_run(
		csim::ScheduleRunInfo {
			.schedule = schedule,
			.executor = executor,
			.registry = registry,
			.timestamp = { 42u },
		}
	);

	// check
	CHECK(seenRegistry == &registry);
	CHECK(seenTick == 42u);

	csim::executor_destroy(executor);
	csim::schedule_destroy(schedule);
}

TEST_CASE("schedule [parallel run matches serial run]") {
	// arrange
	// add then double positions, while velocities are set alongside
	auto const run = [](bool const runInParallel) {
		csim::Schedule const schedule = csim::schedule_create();
		csim::Executor const executor = (
			csim::executor_create(
				csim::ExecutorCreateInfo { .workerCount = 4u, .minChunkSize = 1u }
			)
		);
		srat::array<csim::ScheduleSection, 1> const writePosition {{
			csim::schedule_section_write<TestPosition>(),
		}};
		srat::array<csim::ScheduleSection, 1> const writeVelocity {{
			csim::schedule_section_write<TestVelocity>(),
		}};
		csim::schedule_system_add(
			schedule,
			csim::ScheduleSystemCreateInfo {
				.name = "add",
				.sections = { writePosition.ptr(), writePosition.size() },
				.fn = [](csim::ScheduleSystemContext const & context) {
					for (auto [entity, position] :
						context.registry.view<TestPosition>().each()
					) {
						position.value += 3;
					}
				},
			}
		);
		csim::schedule_system_add(
			schedule,
			csim::ScheduleSystemCreateInfo {
				.name = "velocity",
				.sections = { writeVelocity.ptr(), writeVelocity.size() },
				.fn = [](csim::ScheduleSystemContext const & context) {
					for (auto [entity, velocity] :
						context.registry.view<TestVelocity>().each()
					) {
						velocity.value = 7;
					}
				},
			}
		);
		csim::schedule_system_add(
			schedule,
			csim::ScheduleSystemCreateInfo {
				.name = "double",
				.sections = { writePosition.ptr(), writePosition.size() },
				.fn = [](csim::ScheduleSystemContext const & context) {
					for (auto [entity, position] :
						context.registry.view<TestPosition>().each()
					) {
						position.value *= 2;
					}
				},
			}
		);

		entt::registry registry;
		for (i32 index = 0; index < 64; ++index) {
			entt::entity const entity = registry.create();
			registry.emplace<TestPosition>(entity, index);
			registry.emplace<TestVelocity>(entity, 0);
		}
		for (u64 tick = 0u; tick < 8u; ++tick) {
			csim::schedule_run(
				csim::ScheduleRunInfo {
					.schedule = schedule,
					.executor = executor,
					.registry = registry,
					.timestamp = { tick },
					.runInParallel = runInParallel,
				}
			);
		}

		std::vector<i32> positions;
		for (auto [entity, position] : registry.view<TestPosition>().each()) {
			positions.emplace_back(position.value);
		}
		csim::executor_destroy(executor);
		csim::schedule_destroy(schedule);
		return positions;
	};

	// check
	std::vector<i32> const serial = run(false);
	for (u32 attempt = 0u; attempt < 20u; ++attempt) {
		CHECK(run(true) == serial);
	}
}
