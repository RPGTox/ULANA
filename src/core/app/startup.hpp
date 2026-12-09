// Startup checks: user folder writable, temp emptied, leftover
// atomic-write temp files removed.
#pragma once

#include "core/fs/fs.hpp"
#include "core/paths.hpp"

namespace ulana {

// Creates the user folder and probes a write in user/temp. False: read-only folder.
bool check_user_folder_writable(IFileSystem& fs, const Root& root);
// Empties user/temp (files and sub-folders), keeping the folder itself.
int clear_temp(IFileSystem& fs, const Root& root);
// Removes "<name>.tmp-<pid>" files left by an interrupted atomic write in the user folder and
// its games/* folders. Returns how many were removed.
int remove_leftover_tmp_files(IFileSystem& fs, const Root& root);

}  // namespace ulana
