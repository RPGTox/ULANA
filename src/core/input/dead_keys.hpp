// Dead keys in key-capture mode (without this, "^" and "¨" did not work). The keyboard hook reads the keys
// without changing Windows' keyboard state, so Windows never combines a dead key with the next letter: the hook
// keeps the dead key and combines it here. `dead` is the dead key's spacing character ('^', U+00A8 '¨', '`',
// U+00B4 '´', '~', U+00B8 '¸'); the result is the accented letter, or 0 when the pair has none (then the dead
// character and the letter are typed one after the other, as Windows does). OS-free.
#pragma once

namespace ulana {

constexpr char32_t compose_dead_key(char32_t dead, char32_t base) {
  struct Row {
    char32_t base, grave, acute, circumflex, tilde, diaeresis, cedilla;
  };
  constexpr Row rows[] = {
      {U'a', U'à', U'á', U'â', U'ã', U'ä', 0},
      {U'A', U'À', U'Á', U'Â', U'Ã', U'Ä', 0},
      {U'e', U'è', U'é', U'ê', 0, U'ë', 0},
      {U'E', U'È', U'É', U'Ê', 0, U'Ë', 0},
      {U'i', U'ì', U'í', U'î', U'ĩ', U'ï', 0},
      {U'I', U'Ì', U'Í', U'Î', U'Ĩ', U'Ï', 0},
      {U'o', U'ò', U'ó', U'ô', U'õ', U'ö', 0},
      {U'O', U'Ò', U'Ó', U'Ô', U'Õ', U'Ö', 0},
      {U'u', U'ù', U'ú', U'û', U'ũ', U'ü', 0},
      {U'U', U'Ù', U'Ú', U'Û', U'Ũ', U'Ü', 0},
      {U'y', U'ỳ', U'ý', U'ŷ', U'ỹ', U'ÿ', 0},
      {U'Y', U'Ỳ', U'Ý', U'Ŷ', U'Ỹ', U'Ÿ', 0},
      {U'n', U'ǹ', U'ń', 0, U'ñ', 0, U'ņ'},
      {U'N', U'Ǹ', U'Ń', 0, U'Ñ', 0, U'Ņ'},
      {U'c', 0, U'ć', U'ĉ', 0, 0, U'ç'},
      {U'C', 0, U'Ć', U'Ĉ', 0, 0, U'Ç'},
  };
  for (const Row& r : rows) {
    if (r.base != base) continue;
    switch (dead) {
      case U'`': return r.grave;
      case U'´': case U'\'': return r.acute;
      case U'^': return r.circumflex;
      case U'~': return r.tilde;
      case U'¨': case U'"': return r.diaeresis;
      case U'¸': return r.cedilla;
      default: return 0;
    }
  }
  return 0;
}

}  // namespace ulana
