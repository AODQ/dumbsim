#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>

// reports every line wider than the column limit, with tabs expanded
// usage: line-length <max-columns> <tab-width> <files ...>

static
auto impl_line_columns(std::string_view const line, int const tabWidth) -> int
{
	int columns = 0;
	for (char const c : line) {
		int const nextTabStop = (columns / tabWidth + 1) * tabWidth;
		columns = (c == '\t') ? nextTabStop : columns + 1;
	}
	return columns;
}

auto main(int const argc, char const * const * const argv) -> int
{
	if (argc < 3) {
		std::fprintf(
			stderr,
			"usage: line-length <max> <tab-width> <files ...>\n"
		);
		return 2;
	}
	int const maxColumns = std::atoi(argv[1]);
	int const tabWidth = std::atoi(argv[2]);

	for (int fileIndex = 3; fileIndex < argc; ++fileIndex) {
		char const * const path = argv[fileIndex];
		std::ifstream file { path };
		std::string line;
		for (int lineNumber = 1; std::getline(file, line); ++lineNumber) {
			int const columns = impl_line_columns(line, tabWidth);
			if (columns <= maxColumns) { continue; }
			std::printf(
				"%s:%d:%d: warning: line is %d columns, limit is %d\n",
				path, lineNumber, maxColumns + 1, columns, maxColumns
			);
		}
	}
	return 0;
}
