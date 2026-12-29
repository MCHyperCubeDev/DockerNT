// Reads the Windows this computer runs, in place of an image. Nothing there is ever written to.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

#include "image.hpp"

namespace setup {

struct Live {
    Node tree;                                          // what was asked for, as an image would have it
    std::unordered_map<const Node*, std::string> from;  // where each file is
    std::vector<std::string> skipped;                   // what cannot be read: "path: why"
};

// `host` has the folders of drive C: below it, and in "hives" the parts of the registry a running Windows keeps locked. `parts`
// are whole files and directories; of System32 and SysWOW64 the files right in them come too, and of WinSxS the common controls.
void read_live(const std::string& host, const std::vector<std::string>& parts, Live& live);

// PROCESSOR_ARCHITECTURE_* of a program or DLL; -1 if it is none.
int architecture_of(const std::string& file);

// Copies a file and its time. Returns why it cannot be read, or nothing; fails if it cannot be written.
std::string copy_file(const std::string& from, const std::string& to);

}  // namespace setup
