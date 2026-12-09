// Folder watcher: ReadDirectoryChangesW on its own thread; `changed` is called (coalesced) when
// a file appears or is written in the folder. Linux counterpart: inotify.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>

#include "core/platform/network.hpp"

namespace ulana::win32 {

// nullptr when the folder cannot be opened for watching (the file bridge then polls).
std::unique_ptr<IFolderWatcher> make_folder_watcher(const std::filesystem::path& dir, std::function<void()> changed);

}  // namespace ulana::win32
