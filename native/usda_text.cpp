#include "usda_text.h"

#include <functional>

namespace editor {
namespace {
// Walks .usda text and says, for each byte, whether it is inside a string
// ("...", '...', """...""", '''...''') or an asset path (@...@, @@@...@@@).
// Comments (# to the end of the line) count as outside: their newline ends them.
void scan(const std::string& text, const std::function<void(size_t index, bool quoted, bool triple)>& visit) {
  enum class State { Outside, Comment, Single, Triple, Asset, TripleAsset };
  State state = State::Outside;
  char quote = 0;
  auto at = [&](size_t i, const char* token) { return text.compare(i, 3, token) == 0; };
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    switch (state) {
    case State::Outside:
      visit(i, false, false);
      if (c == '#') state = State::Comment;
      else if (at(i, "\"\"\"") || at(i, "'''")) {
        quote = c; state = State::Triple;
        visit(i + 1, false, false); visit(i + 2, false, false); i += 2;
      } else if (c == '"' || c == '\'') { quote = c; state = State::Single; }
      else if (at(i, "@@@")) { state = State::TripleAsset; visit(i + 1, false, false); visit(i + 2, false, false); i += 2; }
      else if (c == '@') state = State::Asset;
      break;
    case State::Comment:
      visit(i, false, false);
      if (c == '\n') state = State::Outside;
      break;
    case State::Single:
      visit(i, true, false);
      if (c == '\\' && i + 1 < text.size()) visit(++i, true, false);
      else if (c == quote) state = State::Outside;
      break;
    case State::Triple: {
      const char closing[4] = {quote, quote, quote, 0};
      if (c == '\\' && i + 1 < text.size()) { visit(i, true, true); visit(++i, true, true); }
      else if (at(i, closing)) { visit(i, true, true); visit(i + 1, true, true); visit(i + 2, true, true); i += 2; state = State::Outside; }
      else visit(i, true, true);
      break;
    }
    case State::Asset:
      visit(i, true, false);
      if (c == '@') state = State::Outside;
      break;
    case State::TripleAsset:
      if (c == '\\' && at(i + 1, "@@@")) { for (int k = 0; k < 4; ++k) visit(i + k, true, true); i += 3; }
      else if (at(i, "@@@")) { visit(i, true, true); visit(i + 1, true, true); visit(i + 2, true, true); i += 2; state = State::Outside; }
      else visit(i, true, true);
      break;
    }
  }
}
}

bool usda_uses_crlf(const std::string& text) {
  const auto newline = text.find('\n');
  return newline != std::string::npos && newline > 0 && text[newline - 1] == '\r';
}

std::string usda_line_ends(const std::string& text, bool crlf) {
  if (!crlf) return text;
  std::string result;
  result.reserve(text.size() + text.size() / 32);
  scan(text, [&](size_t i, bool quoted, bool) {
    if (text[i] == '\n' && !quoted && (i == 0 || text[i - 1] != '\r')) result += '\r';
    result += text[i];
  });
  return result;
}

std::string usda_escaped_string_crs(const std::string& text) {
  std::string result;
  result.reserve(text.size());
  scan(text, [&](size_t i, bool quoted, bool triple) {
    if (text[i] == '\r' && quoted && triple) result += "\\r";
    else result += text[i];
  });
  return result;
}
}
