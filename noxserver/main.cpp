// noxserver: a NoX Core game hosted without a window. README.txt says how to use it.
#include "hosting.hpp"

#include <cstdio>
#include <exception>

int main(int argc, char** argv)
{
    try {
        noxserver::Settings settings;
        settings.programDir = noxserver::programFolder(argc > 0 ? argv[0] : nullptr);
        noxserver::loadMods(settings.programDir);
        const std::vector<std::string> arguments(argv + (argc > 0 ? 1 : 0), argv + argc);
        if (arguments.empty() || arguments.front() == "--help" || arguments.front() == "-h") {
            std::fputs(noxserver::usage().c_str(), stdout);
            return arguments.empty() ? 2 : 0;
        }
        if (const auto problem = noxserver::readArguments(arguments, settings)) {
            std::fprintf(stderr, "error: %s\n", problem->c_str());
            return 2;
        }
        return noxserver::serve(settings);
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "error: %s\n", ex.what());
        return 1;
    }
}
