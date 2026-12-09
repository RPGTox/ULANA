// A plain std::filesystem IFileSystem for engine tests that convert real (multi-GB) model files. Test code only.
#pragma once

#include <fstream>
#include <system_error>

#include "core/fs/fs.hpp"

namespace test {

class StdFileSystem final : public ulana::GuardedFileSystem {
 public:
  ulana::FsResult<std::string> read_text(const std::filesystem::path& p) override {
    std::ifstream in(p, std::ios::binary);
    if (!in) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, p.string()});
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }
  ulana::FsResult<std::vector<ulana::DirEntry>> list(const std::filesystem::path& dir) override {
    std::error_code ec;
    std::vector<ulana::DirEntry> out;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) out.push_back({e.path(), e.is_directory()});
    if (ec) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, dir.string()});
    return out;
  }
  ulana::FsResult<ulana::FileInfo> stat(const std::filesystem::path& p) override {
    std::error_code ec;
    const auto st = std::filesystem::status(p, ec);
    if (ec || !std::filesystem::exists(st)) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, p.string()});
    ulana::FileInfo i;
    i.is_directory = std::filesystem::is_directory(st);
    if (!i.is_directory) i.size = std::filesystem::file_size(p, ec);
    return i;
  }
  ulana::FsResult<std::unique_ptr<ulana::IReadHandle>> open_read(const std::filesystem::path& p) override {
    auto h = std::make_unique<Reader>(p);
    if (!h->in) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, p.string()});
    return std::unique_ptr<ulana::IReadHandle>(std::move(h));
  }
  std::optional<std::uint64_t> free_space(const std::filesystem::path&) override { return std::nullopt; }

 protected:
  ulana::FsResult<void> do_write_atomic(const std::filesystem::path& p, std::string_view d) override {
    // Like the real file system: no file in a folder that does not exist.
    std::ofstream o(p, std::ios::binary | std::ios::trunc);
    if (!o) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, "no folder for " + p.string()});
    o.write(d.data(), static_cast<std::streamsize>(d.size()));
    return {};
  }
  ulana::FsResult<void> do_append(const std::filesystem::path& p, std::string_view d) override {
    std::ofstream o(p, std::ios::binary | std::ios::app);
    o.write(d.data(), static_cast<std::streamsize>(d.size()));
    return {};
  }
  ulana::FsResult<void> do_rename(const std::filesystem::path& a, const std::filesystem::path& b) override {
    std::error_code ec;
    std::filesystem::rename(a, b, ec);
    if (ec) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::Io, ec.message()});
    return {};
  }
  ulana::FsResult<void> do_remove(const std::filesystem::path& p) override {
    std::error_code ec;
    if (!std::filesystem::remove(p, ec)) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, p.string()});
    return {};
  }
  ulana::FsResult<void> do_create_directories(const std::filesystem::path& p) override {
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return {};
  }
  ulana::FsResult<std::unique_ptr<ulana::IWriteHandle>> do_open_append(const std::filesystem::path& p) override {
    auto w = std::make_unique<Writer>(p);
    if (!w->o) return ulana::unexpected(ulana::FsError{ulana::FsError::Code::NotFound, "no folder for " + p.string()});
    return std::unique_ptr<ulana::IWriteHandle>(std::move(w));
  }

 private:
  struct Reader final : ulana::IReadHandle {
    explicit Reader(const std::filesystem::path& p) : in(p, std::ios::binary) {
      if (in) {
        in.seekg(0, std::ios::end);
        n = static_cast<std::uint64_t>(in.tellg());
      }
    }
    ulana::FsResult<std::string> read_at(std::uint64_t off, std::size_t len) override {
      if (off >= n) return std::string();
      len = static_cast<std::size_t>(std::min<std::uint64_t>(len, n - off));
      std::string s(len, '\0');
      in.clear();
      in.seekg(static_cast<std::streamoff>(off));
      in.read(s.data(), static_cast<std::streamsize>(len));
      return s;
    }
    std::uint64_t size() const override { return n; }
    std::ifstream in;
    std::uint64_t n = 0;
  };
  struct Writer final : ulana::IWriteHandle {
    explicit Writer(const std::filesystem::path& p) : o(p, std::ios::binary | std::ios::app) {
      std::error_code ec;
      n = std::filesystem::exists(p, ec) ? std::filesystem::file_size(p, ec) : 0;
    }
    ulana::FsResult<void> write(std::string_view d) override {
      o.write(d.data(), static_cast<std::streamsize>(d.size()));
      n += d.size();
      return {};
    }
    ulana::FsResult<void> flush() override {
      o.flush();
      return {};
    }
    std::uint64_t size() const override { return n; }
    ulana::FsResult<void> close() override {
      o.close();
      return {};
    }
    std::ofstream o;
    std::uint64_t n = 0;
  };
};

}  // namespace test
