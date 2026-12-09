// Zip archives in memory: a thin wrapper over miniz used by the profile export and
// import. Only memory buffers: the caller reads and writes the bytes through IFileSystem. OS-free.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/expected.hpp"

namespace ulana::zip {

struct Entry {
  std::string name;  // UTF-8, '/' separators
  std::string data;
};

// Writes a zip (deflate level 6, UTF-8 flag set, entries in the given order). Error text on failure.
Expected<std::string, std::string> write(const std::vector<Entry>& entries);

// One central-directory record, as the archive declares it (nothing is decompressed).
struct Info {
  std::uint32_t index = 0;
  std::string raw_name;          // bytes as stored
  bool utf8_flag = false;        // general purpose bit 11
  bool is_directory = false;
  bool encrypted = false;
  bool supported = true;         // compression method miniz can read (stored / deflate)
  std::uint32_t external_attr = 0;
  std::uint16_t version_made_by = 0;
  std::uint64_t uncompressed_size = 0;
};

class Reader {
 public:
  Reader();
  ~Reader();
  Reader(const Reader&) = delete;
  Reader& operator=(const Reader&) = delete;

  // Opens an archive held in `bytes` (which must outlive the reader). False: not a readable zip.
  bool open(std::string_view bytes);
  std::size_t count() const;
  Info info(std::uint32_t index) const;
  // Decompresses an entry, refusing more than `max_size` bytes; nullopt when damaged (size or CRC-32 mismatch).
  std::optional<std::string> extract(std::uint32_t index, std::uint64_t max_size) const;

 private:
  struct Impl;
  Impl* impl_;
};

// Decodes an entry name to UTF-8: as is when the UTF-8 flag is set or the bytes are valid UTF-8, else CP437.
std::string decode_name(const std::string& raw, bool utf8_flag);
bool valid_utf8(std::string_view s);

}  // namespace ulana::zip
