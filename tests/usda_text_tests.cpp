// Line ends of saved .usda text (native/usda_text.h), without USD.
#include "usda_text.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace editor;
namespace {
void check(bool condition, const std::string& message) { if (!condition) throw std::runtime_error(message); }
}

int main() {
  try {
    check(usda_uses_crlf("#usda 1.0\r\n(\r\n") && !usda_uses_crlf("#usda 1.0\n(\r\n") && !usda_uses_crlf("#usda 1.0"), "First line end");
    // LF files are written as USD writes them.
    const std::string lf = "#usda 1.0\ndef \"A\"\n{\n}\n";
    check(usda_line_ends(lf, false) == lf, "LF stays LF");
    check(usda_line_ends(lf, true) == "#usda 1.0\r\ndef \"A\"\r\n{\r\n}\r\n", "CRLF outside strings");
    check(usda_line_ends("a\r\nb\n", true) == "a\r\nb\r\n", "An existing CRLF is not doubled");
    // Newlines inside strings are values: never changed.
    const std::string strings =
      "def \"A\"\n{\n"
      "    uniform token ui:description = \"\"\"two\\r\nlines\"\"\"\n"
      "    string s = '''x\ny'''\n"
      "    string quoted = \"a \\\"\\\"\\\" not triple\"\n"
      "    asset a = @@@a\nb@@@\n"
      "    asset p = @c.usda@  # \"\"\" a comment, not a string\n"
      "}\n";
    check(usda_line_ends(strings, true) ==
      "def \"A\"\r\n{\r\n"
      "    uniform token ui:description = \"\"\"two\\r\nlines\"\"\"\r\n"
      "    string s = '''x\ny'''\r\n"
      "    string quoted = \"a \\\"\\\"\\\" not triple\"\r\n"
      "    asset a = @@@a\nb@@@\r\n"
      "    asset p = @c.usda@  # \"\"\" a comment, not a string\r\n"
      "}\r\n", "Strings keep their newlines: " + usda_line_ends(strings, true));
    // A raw CR inside a multi-line string is spelled \r, as USD writes it; CRs of
    // line ends stay.
    check(usda_escaped_string_crs("t = \"\"\"a\r\nb\"\"\"\r\nu = \"c\"\r\n") == "t = \"\"\"a\\r\nb\"\"\"\r\nu = \"c\"\r\n", "CR spelling");
    // Kit's CRLF file and USD's LF export of it, put back to CRLF: equal apart from that spelling.
    const std::string kit = "#usda 1.0\r\nt = \"\"\"a\r\nb\"\"\"\r\n";
    const std::string usd = "#usda 1.0\nt = \"\"\"a\\r\nb\"\"\"\n";
    check(usda_line_ends(usd, usda_uses_crlf(kit)) == usda_escaped_string_crs(kit), "Kit's text round-trips apart from the CR spelling");
    std::cout << "usda text tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
