#include <array>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>

// fails the build when core logic reaches past its interface, by including
//   the simulation, entt, or anything outside its own folder
// usage: boundary-check <files ...>

// what core logic must never include, by the start of the path
static constexpr std::array<std::string_view, 13> skImplForbidden {{
	"sim/", "scenario/", "city/", "render/", "app/", "viewport/", "shim/",
	"core/", "entt/", "taskflow/", "imgui", "glad/", "GLFW/",
}};

// returns what the line includes, or nothing if it includes nothing
static
auto impl_included(std::string_view line) -> std::string_view
{
	std::size_t const start = line.find_first_not_of(" \t");
	if (start == std::string_view::npos) { return {}; }
	line.remove_prefix(start);
	if (!line.starts_with("#")) { return {}; }
	line.remove_prefix(1u);
	std::size_t const word = line.find_first_not_of(" \t");
	if (word == std::string_view::npos) { return {}; }
	line.remove_prefix(word);
	if (!line.starts_with("include")) { return {}; }
	std::size_t const open = line.find_first_of("<\"");
	if (open == std::string_view::npos) { return {}; }
	char const close = line[open] == '<' ? '>' : '"';
	std::size_t const end = line.find(close, open + 1u);
	if (end == std::string_view::npos) { return {}; }
	return line.substr(open + 1u, end - open - 1u);
}

// returns true if core logic may include the path
static
auto impl_allowed(std::string_view const path) -> bool
{
	if (path.find("..") != std::string_view::npos) { return false; }
	if (path.find("src/") != std::string_view::npos) { return false; }
	for (std::string_view const forbidden : skImplForbidden) {
		if (path.starts_with(forbidden)) { return false; }
	}
	return true;
}

auto main(int const argc, char const * const * const argv) -> int
{
	int failures = 0;
	for (int fileIndex = 1; fileIndex < argc; ++fileIndex) {
		char const * const path = argv[fileIndex];
		std::ifstream file { path };
		std::string line;
		for (int lineNumber = 1; std::getline(file, line); ++lineNumber) {
			std::string_view const included = impl_included(line);
			if (included.empty() || impl_allowed(included)) { continue; }
			std::printf(
				"%s:%d:1: error: core logic may not include <%.*s>, only its "
				"interface (logic/api) and its own code; propose an interface "
				"change instead\n",
				path,
				lineNumber,
				static_cast<int>(included.size()),
				included.data()
			);
			failures += 1;
		}
	}
	return failures == 0 ? 0 : 1;
}
