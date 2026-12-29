// Windows as it was before anybody used it, for a public desktop that goes back to that (launch/public.py).
//
// Beside the root there is then ROOT.pristine/files with another name for each of its files, a hard link: the file's inode number. Before
// a program may write to such a file, what is in it goes to ROOT.pristine/copies, under the same number, and that other name goes. So only
// what is written to takes room a second time, and going back takes no longer than looking through the names.
#pragma once
#include <string>

namespace pn {

void pristine_init(const std::string& root);
// For a file that has just been opened for writing. False, with an errno, when its contents could not be kept: then it must not be written to.
bool keep_pristine(int fd);

}  // namespace pn
