# The dedicated server (noxserver): a game hosted with no window, on noxcore and the game modes
# alone (no SDL). How to run one: README.txt.
add_library(noxserver_hosting STATIC hosting.cpp)
target_include_directories(noxserver_hosting PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(noxserver_hosting PUBLIC nox::core nox::modes PRIVATE nox_warnings)

add_executable(noxserver main.cpp)
target_link_libraries(noxserver PRIVATE noxserver_hosting nox_warnings)
