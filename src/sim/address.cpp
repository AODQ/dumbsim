#include <sim/address.hpp>

#include <string>
#include <unordered_map>

// -----------------------------------------------------------------------------
// -- impl
// -----------------------------------------------------------------------------

// every address, by site id
static
auto impl_addresses() -> std::unordered_map<u64, std::string> &
{
	static std::unordered_map<u64, std::string> sAddresses {};
	return sAddresses;
}

// -----------------------------------------------------------------------------
// -- address
// -----------------------------------------------------------------------------

auto csim::address_set(
	WorldSite const site,
	std::string_view const text
) -> void
{
	impl_addresses()[site.id] = std::string { text };
}

auto csim::address_of_site(
	WorldSite const site
) -> std::optional<std::string_view>
{
	auto const found = impl_addresses().find(site.id);
	if (found == impl_addresses().end()) { return std::nullopt; }
	return std::string_view { found->second };
}

auto csim::addresses_clear() -> void
{
	impl_addresses().clear();
}
