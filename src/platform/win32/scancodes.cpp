#include "platform/win32/scancodes.hpp"

#include <array>
#include <utility>

namespace ulana::win32 {

namespace {
struct Entry {
  std::uint16_t scan;
  std::string_view code;
};

constexpr Entry kTable[] = {
    {0x01, "Escape"},       {0x02, "Digit1"},        {0x03, "Digit2"},       {0x04, "Digit3"},
    {0x05, "Digit4"},       {0x06, "Digit5"},        {0x07, "Digit6"},       {0x08, "Digit7"},
    {0x09, "Digit8"},       {0x0A, "Digit9"},        {0x0B, "Digit0"},       {0x0C, "Minus"},
    {0x0D, "Equal"},        {0x0E, "Backspace"},     {0x0F, "Tab"},          {0x10, "KeyQ"},
    {0x11, "KeyW"},         {0x12, "KeyE"},          {0x13, "KeyR"},         {0x14, "KeyT"},
    {0x15, "KeyY"},         {0x16, "KeyU"},          {0x17, "KeyI"},         {0x18, "KeyO"},
    {0x19, "KeyP"},         {0x1A, "BracketLeft"},   {0x1B, "BracketRight"}, {0x1C, "Enter"},
    {0x1D, "ControlLeft"},  {0x1E, "KeyA"},          {0x1F, "KeyS"},         {0x20, "KeyD"},
    {0x21, "KeyF"},         {0x22, "KeyG"},          {0x23, "KeyH"},         {0x24, "KeyJ"},
    {0x25, "KeyK"},         {0x26, "KeyL"},          {0x27, "Semicolon"},    {0x28, "Quote"},
    {0x29, "Backquote"},    {0x2A, "ShiftLeft"},     {0x2B, "Backslash"},    {0x2C, "KeyZ"},
    {0x2D, "KeyX"},         {0x2E, "KeyC"},          {0x2F, "KeyV"},         {0x30, "KeyB"},
    {0x31, "KeyN"},         {0x32, "KeyM"},          {0x33, "Comma"},        {0x34, "Period"},
    {0x35, "Slash"},        {0x36, "ShiftRight"},    {0x37, "NumpadMultiply"}, {0x38, "AltLeft"},
    {0x39, "Space"},        {0x3A, "CapsLock"},      {0x3B, "F1"},           {0x3C, "F2"},
    {0x3D, "F3"},           {0x3E, "F4"},            {0x3F, "F5"},           {0x40, "F6"},
    {0x41, "F7"},           {0x42, "F8"},            {0x43, "F9"},           {0x44, "F10"},
    {0x45, "Pause"},        {0x46, "ScrollLock"},    {0x47, "Numpad7"},      {0x48, "Numpad8"},
    {0x49, "Numpad9"},      {0x4A, "NumpadSubtract"}, {0x4B, "Numpad4"},     {0x4C, "Numpad5"},
    {0x4D, "Numpad6"},      {0x4E, "NumpadAdd"},     {0x4F, "Numpad1"},      {0x50, "Numpad2"},
    {0x51, "Numpad3"},      {0x52, "Numpad0"},       {0x53, "NumpadDecimal"}, {0x56, "IntlBackslash"},
    {0x57, "F11"},          {0x58, "F12"},           {0x64, "F13"},          {0x65, "F14"},
    {0x66, "F15"},          {0x67, "F16"},           {0x68, "F17"},          {0x69, "F18"},
    {0x6A, "F19"},          {0x6B, "F20"},           {0x6C, "F21"},          {0x6D, "F22"},
    {0x6E, "F23"},          {0x70, "KanaMode"},      {0x73, "IntlRo"},       {0x76, "F24"},
    {0x79, "Convert"},      {0x7B, "NonConvert"},    {0x7D, "IntlYen"},
    {0xE01C, "NumpadEnter"}, {0xE01D, "ControlRight"}, {0xE035, "NumpadDivide"}, {0xE037, "PrintScreen"},
    {0xE038, "AltRight"},   {0xE045, "NumLock"},     {0xE047, "Home"},       {0xE048, "ArrowUp"},
    {0xE049, "PageUp"},     {0xE04B, "ArrowLeft"},   {0xE04D, "ArrowRight"}, {0xE04F, "End"},
    {0xE050, "ArrowDown"},  {0xE051, "PageDown"},    {0xE052, "Insert"},     {0xE053, "Delete"},
    {0xE05B, "MetaLeft"},   {0xE05C, "MetaRight"},   {0xE05D, "ContextMenu"},
};
}  // namespace

std::optional<std::string_view> code_from_scancode(std::uint16_t scan) {
  for (const auto& e : kTable) {
    if (e.scan == scan) return e.code;
  }
  return std::nullopt;
}

std::optional<std::uint16_t> scancode_from_code(std::string_view code) {
  for (const auto& e : kTable) {
    if (e.code == code) return e.scan;
  }
  return std::nullopt;
}

}  // namespace ulana::win32
