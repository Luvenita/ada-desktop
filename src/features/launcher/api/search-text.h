#pragma once
// Text folding shared by the launcher's app search and its file name index: lower case, Turkish letters
// mapped to their plain form ("Çamaşır" -> "camasir"), other diacritics removed.
#include <string>
#include <string_view>

namespace ada::sys {

wchar_t fold_turkish_char(wchar_t ch);
bool is_combining_mark(wchar_t ch, WORD ctype3);
std::wstring normalize_search_text(std::wstring_view src);
bool is_word_separator(wchar_t ch);

} // namespace ada::sys
