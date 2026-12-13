include(FetchContent)

# Every dependency is pinned to a tag. Bump deliberately, never float.

FetchContent_Declare(
	entt
	GIT_REPOSITORY https://github.com/skypjack/entt.git
	GIT_TAG v3.16.0
	GIT_SHALLOW TRUE
)

# Header-only. SOURCE_SUBDIR points at a folder with no CMakeLists.txt, so
# the sources are only downloaded and Taskflow's own build is skipped.
FetchContent_Declare(
	taskflow
	GIT_REPOSITORY https://github.com/taskflow/taskflow.git
	GIT_TAG v3.11.0
	GIT_SHALLOW TRUE
	SOURCE_SUBDIR do-not-build
)

FetchContent_MakeAvailable(entt taskflow)

find_package(Threads REQUIRED)
add_library(crime-sim-taskflow INTERFACE)
target_include_directories(
	crime-sim-taskflow
	SYSTEM INTERFACE
	${taskflow_SOURCE_DIR}
)
target_link_libraries(
	crime-sim-taskflow
	INTERFACE Threads::Threads
)

if(CRIME_SIM_BUILD_TESTS)
	FetchContent_Declare(
		doctest
		GIT_REPOSITORY https://github.com/doctest/doctest.git
		GIT_TAG v2.5.3
		GIT_SHALLOW TRUE
	)
	set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(doctest)
endif()

if(CRIME_SIM_BUILD_APP)
	FetchContent_Declare(
		imgui
		GIT_REPOSITORY https://github.com/ocornut/imgui.git
		GIT_TAG v1.93.1-docking
		GIT_SHALLOW TRUE
		SOURCE_SUBDIR do-not-build
	)
	FetchContent_Declare(
		glfw
		GIT_REPOSITORY https://github.com/glfw/glfw.git
		GIT_TAG 3.4
		GIT_SHALLOW TRUE
	)
	set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
	set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
	set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)

	# Pre-generated glad (GL core), so no python is needed at build time.
	# The repository has no tags, so it is pinned to a commit.
	FetchContent_Declare(
		glad
		GIT_REPOSITORY https://github.com/libigl/libigl-glad.git
		GIT_TAG 651a425101365aa6e8504988ef9bb363d066c5ee
	)

	# Node graphs in imgui, for the evidence board. Its releases are older than
	#   the imgui above, so it is pinned to a commit that builds against it.
	FetchContent_Declare(
		imnodes
		GIT_REPOSITORY https://github.com/Nelarius/imnodes.git
		GIT_TAG 2d0c280b07b2f62b120034811cc6e41251673961
		SOURCE_SUBDIR do-not-build
	)

	FetchContent_MakeAvailable(imgui glfw glad imnodes)

	find_package(OpenGL REQUIRED)

	add_library(
		crime-sim-imgui
		STATIC
		${imgui_SOURCE_DIR}/imgui.cpp
		${imgui_SOURCE_DIR}/imgui_demo.cpp
		${imgui_SOURCE_DIR}/imgui_draw.cpp
		${imgui_SOURCE_DIR}/imgui_tables.cpp
		${imgui_SOURCE_DIR}/imgui_widgets.cpp
		${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
		${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
	)
	target_include_directories(
		crime-sim-imgui
		SYSTEM PUBLIC
		${imgui_SOURCE_DIR}
		${imgui_SOURCE_DIR}/backends
	)
	target_compile_definitions(
		crime-sim-imgui
		PUBLIC
		IMGUI_DEFINE_MATH_OPERATORS
	)
	target_link_libraries(
		crime-sim-imgui
		PUBLIC glfw OpenGL::GL
	)

	# built on its own, as it sets up imgui's math operators itself
	add_library(
		crime-sim-imnodes
		STATIC
		${imnodes_SOURCE_DIR}/imnodes.cpp
	)
	target_include_directories(
		crime-sim-imnodes
		SYSTEM PUBLIC
		${imnodes_SOURCE_DIR}
		PRIVATE
		${imgui_SOURCE_DIR}
	)
endif()
