#include <sim/crime-log.hpp>

#include <vector>

static
auto impl_crime_log() -> std::vector<csim::CrimeLogEntry> &
{
	static std::vector<csim::CrimeLogEntry> sLog {};
	return sLog;
}

// -----------------------------------------------------------------------------
// -- crime log
// -----------------------------------------------------------------------------

auto csim::crime_log_add(CrimeLogEntry const & entry) -> void
{
	impl_crime_log().emplace_back(entry);
}

auto csim::crime_log() -> srat::slice<CrimeLogEntry const>
{
	std::vector<CrimeLogEntry> const & log = impl_crime_log();
	if (log.empty()) { return {}; }
	return { log.data(), log.size() };
}

auto csim::crime_log_clear() -> void
{
	impl_crime_log().clear();
}
