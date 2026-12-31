// Runs a program and waits for it (curl, the shortcut tools).
#pragma once
#include <string>
#include <vector>

namespace nx {

// argv[0] is looked up in PATH. No console window, no input or output. The program's exit code, or -1 if it could not
// start or was killed. It waits however long the program takes: give curl a --max-time.
int run_process(const std::vector<std::string>& argv);

}  // namespace nx
