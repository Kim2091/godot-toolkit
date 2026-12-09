#pragma once
// Line ends of .usda text, kept as the file had them. USD writes LF; a layer read
// from a file with CRLF line ends (RTX Remix Toolkit on Windows writes those) is
// written back with CRLF, so saving it changes only what was edited.
//
// Newlines inside strings are part of the value and are never changed: USD keeps a
// raw CR it reads inside a multi-line string, and writes it back as the escape \r.
// That spelling is the one difference a save of a CRLF file may show beyond the
// edit itself; usda_escaped_string_crs gives a file's text in that spelling.
// Kept free of USD so tests/usda_text_tests.cpp runs without it.
#include <string>

namespace editor {
// Whether the text's first line ends with CRLF.
bool usda_uses_crlf(const std::string& text);
// The text with each LF outside strings and asset paths (comments included) written as CRLF
// (crlf) or left alone. LFs that already follow a CR are left alone.
std::string usda_line_ends(const std::string& text, bool crlf);
// The text with each raw CR inside a triple-quoted string written as the escape
// \r, as USD writes it.
std::string usda_escaped_string_crs(const std::string& text);
}
