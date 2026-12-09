// One line of typed text with a cursor: Left / Right / Home / End move it, characters go in at
// it, Backspace and Delete remove around it. UTF-8: the cursor is a byte offset that always sits on a character
// boundary. Used by the text box (key-capture mode) and the participants panel. OS-free.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace ulana {

class TextEdit {
 public:
  const std::string& text() const { return text_; }
  std::size_t cursor() const { return cursor_; }
  bool empty() const { return text_.empty(); }

  void clear() {
    text_.clear();
    cursor_ = 0;
  }
  // Replaces the text, cursor at the end.
  void set(std::string text) {
    text_ = std::move(text);
    cursor_ = text_.size();
  }
  // Inserts at the cursor; false when it would pass `max_bytes`.
  bool insert(std::string_view utf8, std::size_t max_bytes = std::string::npos) {
    if (max_bytes != std::string::npos && text_.size() + utf8.size() > max_bytes) return false;
    text_.insert(cursor_, utf8);
    cursor_ += utf8.size();
    return true;
  }
  bool backspace() {
    if (cursor_ == 0) return false;
    const std::size_t from = prev(cursor_);
    text_.erase(from, cursor_ - from);
    cursor_ = from;
    return true;
  }
  bool del() {
    if (cursor_ >= text_.size()) return false;
    text_.erase(cursor_, next(cursor_) - cursor_);
    return true;
  }
  bool left() {
    if (cursor_ == 0) return false;
    cursor_ = prev(cursor_);
    return true;
  }
  bool right() {
    if (cursor_ >= text_.size()) return false;
    cursor_ = next(cursor_);
    return true;
  }
  bool home() {
    const bool moved = cursor_ != 0;
    cursor_ = 0;
    return moved;
  }
  bool end() {
    const bool moved = cursor_ != text_.size();
    cursor_ = text_.size();
    return moved;
  }
  // A cursor key or an editing key: Left, Right, Home, End, Backspace, Delete. True when it was one of them.
  bool key(std::string_view code) {
    if (code == "ArrowLeft") return left(), true;
    if (code == "ArrowRight") return right(), true;
    if (code == "Home") return home(), true;
    if (code == "End") return end(), true;
    if (code == "Backspace") return backspace(), true;
    if (code == "Delete") return del(), true;
    return false;
  }

 private:
  static bool continuation(char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }
  std::size_t prev(std::size_t i) const {
    do --i;
    while (i > 0 && continuation(text_[i]));
    return i;
  }
  std::size_t next(std::size_t i) const {
    do ++i;
    while (i < text_.size() && continuation(text_[i]));
    return i;
  }

  std::string text_;
  std::size_t cursor_ = 0;
};

}  // namespace ulana
