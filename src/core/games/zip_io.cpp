#include "core/games/zip_io.hpp"

#include <cstring>

#include <miniz.h>

namespace ulana::zip {

Expected<std::string, std::string> write(const std::vector<Entry>& entries) {
  mz_zip_archive z;
  mz_zip_zero_struct(&z);
  if (!mz_zip_writer_init_heap(&z, 0, 64 * 1024)) return unexpected(std::string("could not start the archive"));
  for (const auto& e : entries) {
    // Default flags: miniz sets the UTF-8 name flag (bit 11) unless MZ_ZIP_FLAG_ASCII_FILENAME is given.
    if (!mz_zip_writer_add_mem_ex(&z, e.name.c_str(), e.data.data(), e.data.size(), nullptr, 0, MZ_DEFAULT_LEVEL, 0, 0)) {
      const std::string why = mz_zip_get_error_string(mz_zip_get_last_error(&z));
      mz_zip_writer_end(&z);
      return unexpected("could not add " + e.name + " (" + why + ")");
    }
  }
  void* buf = nullptr;
  size_t size = 0;
  if (!mz_zip_writer_finalize_heap_archive(&z, &buf, &size)) {
    mz_zip_writer_end(&z);
    return unexpected(std::string("could not finish the archive"));
  }
  std::string out(static_cast<const char*>(buf), size);
  mz_zip_writer_end(&z);  // frees the heap buffer
  return out;
}

struct Reader::Impl {
  mz_zip_archive z;
  bool open = false;
};

Reader::Reader() : impl_(new Impl) { mz_zip_zero_struct(&impl_->z); }

Reader::~Reader() {
  if (impl_->open) mz_zip_reader_end(&impl_->z);
  delete impl_;
}

bool Reader::open(std::string_view bytes) {
  if (impl_->open) {
    mz_zip_reader_end(&impl_->z);
    impl_->open = false;
  }
  mz_zip_zero_struct(&impl_->z);
  if (bytes.empty()) return false;
  impl_->open = mz_zip_reader_init_mem(&impl_->z, bytes.data(), bytes.size(), 0) != 0;
  return impl_->open;
}

std::size_t Reader::count() const { return impl_->open ? mz_zip_reader_get_num_files(&impl_->z) : 0; }

Info Reader::info(std::uint32_t index) const {
  Info i;
  i.index = index;
  mz_zip_archive_file_stat st;
  if (!mz_zip_reader_file_stat(&impl_->z, index, &st)) {
    i.supported = false;
    return i;
  }
  // The full stored name (m_filename may be truncated to 512 bytes).
  const mz_uint need = mz_zip_reader_get_filename(&impl_->z, index, nullptr, 0);
  if (need > 1) {
    std::string name(need, '\0');
    mz_zip_reader_get_filename(&impl_->z, index, name.data(), need);
    name.resize(std::strlen(name.c_str()));
    i.raw_name = std::move(name);
  }
  i.utf8_flag = (st.m_bit_flag & (1u << 11)) != 0;
  i.is_directory = st.m_is_directory != 0;
  i.encrypted = st.m_is_encrypted != 0 || (st.m_bit_flag & 1u) != 0;
  i.supported = st.m_is_supported != 0;
  i.external_attr = st.m_external_attr;
  i.version_made_by = st.m_version_made_by;
  i.uncompressed_size = st.m_uncomp_size;
  return i;
}

std::optional<std::string> Reader::extract(std::uint32_t index, std::uint64_t max_size) const {
  mz_zip_archive_file_stat st;
  if (!mz_zip_reader_file_stat(&impl_->z, index, &st)) return std::nullopt;
  if (st.m_uncomp_size > max_size) return std::nullopt;
  // A buffer of exactly the declared size: data longer than declared cannot be written, shorter or different data
  // fails miniz's size and CRC-32 checks.
  std::string out(static_cast<std::size_t>(st.m_uncomp_size), '\0');
  if (out.empty()) return out;  // a declared-empty entry is empty, whatever its stored bytes
  if (!mz_zip_reader_extract_to_mem(&impl_->z, index, out.data(), out.size(), 0)) return std::nullopt;
  return out;
}

bool valid_utf8(std::string_view s) {
  std::size_t i = 0;
  while (i < s.size()) {
    const auto c = static_cast<unsigned char>(s[i]);
    std::size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
    if (n == 0 || i + n > s.size()) return false;
    for (std::size_t k = 1; k < n; ++k)
      if ((static_cast<unsigned char>(s[i + k]) >> 6) != 0x2) return false;
    if (n == 2 && c < 0xC2) return false;  // overlong
    i += n;
  }
  return true;
}

namespace {
// CP437 upper half as Unicode code points (the encoding of zips made by old Windows tools).
constexpr char16_t kCp437[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0};

void append_utf8(std::string& out, char32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}
}  // namespace

std::string decode_name(const std::string& raw, bool utf8_flag) {
  if (utf8_flag || valid_utf8(raw)) return raw;
  std::string out;
  for (char ch : raw) {
    const auto c = static_cast<unsigned char>(ch);
    append_utf8(out, c < 0x80 ? char32_t(c) : char32_t(kCp437[c - 0x80]));
  }
  return out;
}

}  // namespace ulana::zip
