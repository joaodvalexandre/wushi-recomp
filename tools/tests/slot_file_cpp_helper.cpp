// Test helper for test_save_tool.py: runs the launcher's own slot code (launcher/src/saves.cpp, no Windows needed)
// so the test can compare its files with tools/save_tool.py byte for byte.
//   slot_file_cpp_helper export <save> <slot> <out>
//   slot_file_cpp_helper import <in> <save> <slot> <backup folder>
#include "saves.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    std::string error;
    if (argc == 5 && std::strcmp(argv[1], "export") == 0)
    {
        if (!saves::exportSlot(argv[2], std::atoi(argv[3]), argv[4], error))
        {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        return 0;
    }
    if (argc == 6 && std::strcmp(argv[1], "import") == 0)
    {
        if (!saves::importSlot(argv[2], argv[3], std::atoi(argv[4]), argv[5], error))
        {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        return 0;
    }
    return 2;
}
