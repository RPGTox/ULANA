#include "platform/win32/folder_watcher.hpp"

#include <windows.h>

#include <atomic>
#include <thread>

#include "core/log/log.hpp"

namespace ulana::win32 {

namespace {

class WinFolderWatcher final : public IFolderWatcher {
 public:
  WinFolderWatcher(HANDLE dir, HANDLE stop_event, std::function<void()> changed)
      : dir_(dir), stop_(stop_event), changed_(std::move(changed)) {
    thread_ = std::thread([this] { run(); });
  }
  ~WinFolderWatcher() override { stop(); }

  void stop() override {
    if (stopped_.exchange(true)) return;
    SetEvent(stop_);
    if (thread_.joinable()) thread_.join();
    CloseHandle(dir_);
    CloseHandle(stop_);
  }

 private:
  void run() {
    alignas(DWORD) char buffer[8192];
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return;
    for (;;) {
      ResetEvent(ov.hEvent);
      DWORD bytes = 0;
      if (!ReadDirectoryChangesW(dir_, buffer, sizeof buffer, FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
                                 nullptr, &ov, nullptr)) {
        log::warn("protocol", "folder watch stopped: error {}", GetLastError());
        break;
      }
      HANDLE waits[2] = {ov.hEvent, stop_};
      const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
      if (w != WAIT_OBJECT_0) {
        CancelIoEx(dir_, &ov);
        WaitForSingleObject(ov.hEvent, 1000);
        break;
      }
      if (!GetOverlappedResult(dir_, &ov, &bytes, FALSE)) break;
      // Coalesced: the reader lists the folder anyway (also after a buffer overflow, bytes == 0).
      if (changed_) changed_();
    }
    CloseHandle(ov.hEvent);
  }

  HANDLE dir_;
  HANDLE stop_;
  std::function<void()> changed_;
  std::atomic<bool> stopped_{false};
  std::thread thread_;
};

}  // namespace

std::unique_ptr<IFolderWatcher> make_folder_watcher(const std::filesystem::path& dir, std::function<void()> changed) {
  HANDLE h = CreateFileW(dir.wstring().c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    log::warn("protocol", "cannot watch {} (error {}): polling instead", dir.generic_string(), GetLastError());
    return nullptr;
  }
  HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!stop) {
    CloseHandle(h);
    return nullptr;
  }
  return std::make_unique<WinFolderWatcher>(h, stop, std::move(changed));
}

}  // namespace ulana::win32
