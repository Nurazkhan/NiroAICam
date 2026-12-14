#ifndef RICH_TEXT_ENGINE_H
#define RICH_TEXT_ENGINE_H

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <vector>
#include "UnicodeFont8x14.h"
#include "CjkFont14x14.h"

// ================= RICH TEXT TYPES & COLORS =================
constexpr uint16_t RT_COL_BG        = 0x0842; // Deep obsidian slate
constexpr uint16_t RT_COL_CARD      = 0x10A4; // Subtle dark card for code/math blocks
constexpr uint16_t RT_COL_CODE_BG   = 0x18E5; // Inline code pill background
constexpr uint16_t RT_COL_BORDER    = 0x2968; // Subtle divider/border
constexpr uint16_t RT_COL_ACCENT    = 0x06BF; // Electric cyan (H1, H2, bullets, quote bar)
constexpr uint16_t RT_COL_MINT      = 0x2FE8; // Mint green (H3, code)
constexpr uint16_t RT_COL_MATH      = 0xFEEA; // Soft warm gold for math formulas
constexpr uint16_t RT_COL_TEXT      = 0xFFFF; // Crisp white
constexpr uint16_t RT_COL_QUOTE     = 0xC638; // Soft cool grey-blue for quotes
constexpr uint16_t RT_COL_ITALIC    = 0xBDF7; // Subtle light tint for *italic*

constexpr int RT_LINE_HEIGHT        = 16;     // 14px glyph + 2px breathing room
constexpr int RT_TEXT_LEFT_PAD      = 6;
constexpr int RT_TEXT_TOP_PAD       = 4;
constexpr int RT_TEXT_BOT_PAD       = 8;

enum LineKind : uint8_t {
  LINE_NORMAL = 0,
  LINE_H1,
  LINE_H2,
  LINE_H3,
  LINE_BULLET,
  LINE_QUOTE,
  LINE_MATH_BLOCK,
  LINE_CODE_BLOCK,
  LINE_HR
};

enum CharStyle : uint8_t {
  STYLE_NORMAL = 0,
  STYLE_BOLD   = 1 << 0,
  STYLE_CODE   = 1 << 1,
  STYLE_MATH   = 1 << 2,
  STYLE_ITALIC = 1 << 3,
  STYLE_ACCENT = 1 << 4
};

struct StyledLine {
  LineKind kind = LINE_NORMAL;
  bool isFirstOfItem  = false;
  uint8_t indentPx    = 0;
  std::vector<uint16_t> cps;
  std::vector<uint8_t>  sty;
};

// ================= UTF-8 HELPERS =================
inline void appendUtf8(String &out, uint16_t cp) {
  if (cp < 0x80) {
    out += (char)cp;
  } else if (cp < 0x800) {
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  } else {
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

// Decodes one UTF-8 codepoint starting at s[idx], advancing idx. Returns 0 for skipped non-BMP.
inline uint16_t decodeUtf8Next(const String &s, int &idx) {
  int n = s.length();
  if (idx >= n) return 0;
  uint8_t b0 = (uint8_t)s[idx++];

  if (b0 < 0x80) {
    return b0;
  } else if ((b0 & 0xE0) == 0xC0 && idx < n) {
    uint8_t b1 = (uint8_t)s[idx++];
    return ((uint16_t)(b0 & 0x1F) << 6) | (b1 & 0x3F);
  } else if ((b0 & 0xF0) == 0xE0 && idx + 1 < n) {
    uint8_t b1 = (uint8_t)s[idx++];
    uint8_t b2 = (uint8_t)s[idx++];
    return ((uint16_t)(b0 & 0x0F) << 12) | ((uint16_t)(b1 & 0x3F) << 6) | (b2 & 0x3F);
  } else if ((b0 & 0xF8) == 0xF0) {
    // 4-byte UTF-8 (emoji, etc.) — skip cleanly
    idx = min(n, idx + 3);
    return 0;
  }
  return 0;
}

inline uint16_t normalizeCodepoint(uint16_t cp) {
  // Map full-width ASCII digits/letters to crisp half-width ASCII while preserving CJK punctuation
  if ((cp >= 0xFF10 && cp <= 0xFF19) || (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A)) {
    return cp - 0xFEE0;
  }
  switch (cp) {
    case 0x201C: case 0x201D: case 0x201E: return '\"'; // Smart double quotes
    case 0x2018: case 0x2019: case 0x2032: return '\''; // Smart single quotes / prime
    case 0x00A0: case 0x2009: case 0x202F: return ' ';  // NBSP / thin spaces
    case 0x2212: return '-';                            // Unicode minus sign
    case 0x2217: return '*';                            // Asterisk operator
    case 0x22C5: return 0x00B7;                         // Dot operator -> middle dot
    default: return cp;
  }
}

inline bool isCjkWide(uint16_t cp) {
  return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xFF00 && cp <= 0xFFEF);
}

inline uint8_t getGlyphWidthPx(uint16_t cp) {
  if (cp == ' ') return UFONT_W;
  if (ufontFindGlyph(cp) != nullptr) return UFONT_W;
  if (cjkFindGlyph(cp) != nullptr) return CJK_W;
  return UFONT_W;
}

inline bool isCjkClosingPunct(uint16_t cp) {
  switch (cp) {
    case 0x3001: case 0x3002: case 0x3009: case 0x300B: case 0x300D:
    case 0x300F: case 0x3011: case 0x3015: case 0xFF01: case 0xFF09:
    case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F:
    case 0xFF3D: case 0xFF5D:
      return true;
    default:
      return false;
  }
}

// ================= LATEX MATH CONVERTER =================
inline uint16_t toSuperscriptCp(char c) {
  switch (c) {
    case '0': return 0x2070; case '1': return 0x00B9; case '2': return 0x00B2;
    case '3': return 0x00B3; case '4': return 0x2074; case '5': return 0x2075;
    case '6': return 0x2076; case '7': return 0x2077; case '8': return 0x2078;
    case '9': return 0x2079; case '+': return 0x207A; case '-': return 0x207B;
    case '=': return 0x207C; case '(': return 0x207D; case ')': return 0x207E;
    case 'n': return 0x207F; case 'i': return 0x2071;
    default: return 0;
  }
}

inline uint16_t toSubscriptCp(char c) {
  switch (c) {
    case '0': return 0x2080; case '1': return 0x2081; case '2': return 0x2082;
    case '3': return 0x2083; case '4': return 0x2084; case '5': return 0x2085;
    case '6': return 0x2086; case '7': return 0x2087; case '8': return 0x2088;
    case '9': return 0x2089; case '+': return 0x208A; case '-': return 0x208B;
    case '=': return 0x208C; case '(': return 0x208D; case ')': return 0x208E;
    case 'a': return 0x2090; case 'e': return 0x2091; case 'i': return 0x1D62;
    case 'j': return 0x2C7C; case 'k': return 0x2096; case 'n': return 0x2099;
    case 'x': return 0x2093;
    default: return 0;
  }
}

inline bool tryConvertScript(const String &arg, bool isSup, String &out) {
  if (arg.length() == 0) return false;
  String tmp;
  for (unsigned int i = 0; i < arg.length(); i++) {
    char c = arg[i];
    if (c == ' ') continue;
    uint16_t mapped = isSup ? toSuperscriptCp(c) : toSubscriptCp(c);
    if (mapped == 0) return false;
    appendUtf8(tmp, mapped);
  }
  if (tmp.length() == 0) return false;
  out += tmp;
  return true;
}

// Reads a balanced {...} group (or single token/command if no braces) starting at pos
inline String readLatexArg(const String &s, int &pos) {
  int n = s.length();
  while (pos < n && s[pos] == ' ') pos++;
  if (pos >= n) return "";

  if (s[pos] == '{') {
    pos++;
    int start = pos;
    int depth = 1;
    while (pos < n && depth > 0) {
      if (s[pos] == '\\' && pos + 1 < n) {
        pos += 2;
        continue;
      }
      if (s[pos] == '{') depth++;
      else if (s[pos] == '}') depth--;
      if (depth > 0) pos++;
    }
    String res = s.substring(start, pos);
    if (pos < n && s[pos] == '}') pos++;
    return res;
  }

  if (s[pos] == '\\') {
    int start = pos++;
    while (pos < n && isAlpha(s[pos])) pos++;
    if (pos == start + 1 && pos < n) pos++;
    return s.substring(start, pos);
  }

  // Single UTF-8 character
  int start = pos;
  decodeUtf8Next(s, pos);
  return s.substring(start, pos);
}

inline bool isSimpleAtom(const String &s) {
  if (s.length() == 0) return true;
  int depth = 0;
  for (unsigned int i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '(') depth++;
    else if (c == ')') depth = max(0, depth - 1);
    else if (depth == 0 && (c == '+' || c == '-' || c == ' ' || c == '=' || c == '/')) {
      return false;
    }
  }
  return true;
}

inline uint16_t lookupLatexSymbol(const String &cmd) {
  // Operators & relations
  if (cmd == "times") return 0x00D7;
  if (cmd == "cdot" || cmd == "centerdot") return 0x00B7;
  if (cmd == "div") return 0x00F7;
  if (cmd == "pm") return 0x00B1;
  if (cmd == "neq" || cmd == "ne") return 0x2260;
  if (cmd == "leq" || cmd == "le" || cmd == "leqslant") return 0x2264;
  if (cmd == "geq" || cmd == "ge" || cmd == "geqslant") return 0x2265;
  if (cmd == "approx" || cmd == "simeq") return 0x2248;
  if (cmd == "equiv") return 0x2261;
  if (cmd == "infty") return 0x221E;
  if (cmd == "propto") return 0x221D;
  if (cmd == "sum") return 0x2211;
  if (cmd == "prod") return 0x220F;
  if (cmd == "int" || cmd == "iint" || cmd == "oint") return 0x222B;
  if (cmd == "partial") return 0x2202;
  if (cmd == "nabla") return 0x2207;
  if (cmd == "angle") return 0x2220;
  if (cmd == "perp") return 0x22A5;
  if (cmd == "parallel") return 0x2225;
  if (cmd == "in") return 0x2208;
  if (cmd == "notin") return 0x2209;
  if (cmd == "subset" || cmd == "subseteq") return 0x2282;
  if (cmd == "supset" || cmd == "supseteq") return 0x2283;
  if (cmd == "cup") return 0x222A;
  if (cmd == "cap") return 0x2229;
  if (cmd == "emptyset" || cmd == "varnothing") return 0x2205;
  if (cmd == "forall") return 0x2200;
  if (cmd == "exists") return 0x2203;
  if (cmd == "to" || cmd == "rightarrow" || cmd == "longrightarrow") return 0x2192;
  if (cmd == "leftarrow" || cmd == "longleftarrow") return 0x2190;
  if (cmd == "leftrightarrow") return 0x2194;
  if (cmd == "Rightarrow" || cmd == "implies" || cmd == "Longrightarrow") return 0x21D2;
  if (cmd == "Leftrightarrow" || cmd == "iff" || cmd == "Longleftrightarrow") return 0x21D4;
  if (cmd == "circ" || cmd == "degree") return 0x00B0;
  if (cmd == "ldots" || cmd == "cdots" || cmd == "dots") return 0x2026;
  if (cmd == "bullet") return 0x2022;
  // Greek lowercase
  if (cmd == "alpha") return 0x03B1;
  if (cmd == "beta") return 0x03B2;
  if (cmd == "gamma") return 0x03B3;
  if (cmd == "delta") return 0x03B4;
  if (cmd == "epsilon" || cmd == "varepsilon") return 0x03B5;
  if (cmd == "zeta") return 0x03B6;
  if (cmd == "eta") return 0x03B7;
  if (cmd == "theta" || cmd == "vartheta") return 0x03B8;
  if (cmd == "lambda") return 0x03BB;
  if (cmd == "mu") return 0x03BC;
  if (cmd == "nu") return 0x03BD;
  if (cmd == "xi") return 0x03BE;
  if (cmd == "pi" || cmd == "varpi") return 0x03C0;
  if (cmd == "rho" || cmd == "varrho") return 0x03C1;
  if (cmd == "sigma" || cmd == "varsigma") return 0x03C3;
  if (cmd == "tau") return 0x03C4;
  if (cmd == "phi" || cmd == "varphi") return 0x03C6;
  if (cmd == "chi") return 0x03C7;
  if (cmd == "psi") return 0x03C8;
  if (cmd == "omega") return 0x03C9;
  // Greek uppercase
  if (cmd == "Gamma") return 0x0393;
  if (cmd == "Delta") return 0x0394;
  if (cmd == "Theta") return 0x0398;
  if (cmd == "Lambda") return 0x039B;
  if (cmd == "Pi") return 0x03A0;
  if (cmd == "Sigma") return 0x03A3;
  if (cmd == "Phi") return 0x03A6;
  if (cmd == "Psi") return 0x03A8;
  if (cmd == "Omega") return 0x03A9;
  return 0;
}

inline String convertLatexToUnicode(const String &src, int depth = 0) {
  if (depth > 6) return src; // Guard against pathological nesting
  String out;
  out.reserve(src.length() + 16);

  int n = src.length();
  int i = 0;

  while (i < n) {
    char c = src[i];

    if (c == '\\') {
      i++;
      if (i >= n) break;

      // Single-char escaped commands
      char next = src[i];
      if (!isAlpha(next)) {
        i++;
        if (next == '\\') {
          out += '\n';
        } else if (next == ',' || next == ';' || next == ':' || next == ' ') {
          out += ' ';
        } else if (next == '!') {
          // negative thin space -> skip
        } else if (next == '|') {
          appendUtf8(out, 0x2225); // ∥
        } else if (next == '{' || next == '}' || next == '%' || next == '_' || next == '$' || next == '&' || next == '#') {
          out += next;
        }
        continue;
      }

      // Multi-letter command name
      int cmdStart = i;
      while (i < n && isAlpha(src[i])) i++;
      String cmd = src.substring(cmdStart, i);

      if (cmd == "frac" || cmd == "dfrac" || cmd == "tfrac" || cmd == "cfrac") {
        String num = convertLatexToUnicode(readLatexArg(src, i), depth + 1);
        String den = convertLatexToUnicode(readLatexArg(src, i), depth + 1);
        num.trim();
        den.trim();
        if (!isSimpleAtom(num)) out += "(" + num + ")";
        else out += num;
        out += "/";
        if (!isSimpleAtom(den)) out += "(" + den + ")";
        else out += den;
      } else if (cmd == "sqrt") {
        // Optional [n] root index
        String rootIdx;
        while (i < n && src[i] == ' ') i++;
        if (i < n && src[i] == '[') {
          i++;
          int rs = i;
          while (i < n && src[i] != ']') i++;
          rootIdx = src.substring(rs, i);
          if (i < n && src[i] == ']') i++;
        }
        String arg = convertLatexToUnicode(readLatexArg(src, i), depth + 1);
        arg.trim();
        if (rootIdx == "3") {
          appendUtf8(out, 0x221B); // ∛
        } else {
          if (rootIdx.length() > 0) {
            if (!tryConvertScript(rootIdx, true, out)) out += rootIdx;
          }
          appendUtf8(out, 0x221A); // √
        }
        // Single short token doesn't need parens (e.g. √2, √x, √Δ)
        int cpCount = 0;
        for (int k = 0; k < (int)arg.length(); ) { decodeUtf8Next(arg, k); cpCount++; }
        if (cpCount <= 2 && isSimpleAtom(arg)) out += arg;
        else out += "(" + arg + ")";
      } else if (cmd == "text" || cmd == "mathrm" || cmd == "mathbf" || cmd == "textbf" ||
                 cmd == "textit" || cmd == "mathit" || cmd == "mathcal" || cmd == "mathbb" ||
                 cmd == "operatorname" || cmd == "boxed") {
        String inner = convertLatexToUnicode(readLatexArg(src, i), depth + 1);
        if (cmd == "boxed") {
          out += "[" + inner + "]";
        } else {
          out += inner;
        }
      } else if (cmd == "begin" || cmd == "end") {
        String env = readLatexArg(src, i);
        (void)env;
        if (cmd == "begin" && out.length() > 0 && out[out.length() - 1] != '\n') {
          out += ' ';
        }
      } else if (cmd == "left" || cmd == "right" || cmd == "big" || cmd == "Big" ||
                 cmd == "bigg" || cmd == "Bigg" || cmd == "displaystyle" || cmd == "textstyle" ||
                 cmd == "limits" || cmd == "nolimits") {
        // Skip sizing/layout prefix; next delimiter char (e.g. '(', ')', '|', '.') handled normally
        while (i < n && src[i] == ' ') i++;
        if ((cmd == "left" || cmd == "right") && i < n && src[i] == '.') {
          i++; // Invisible delimiter \left. or \right.
        }
      } else if (cmd == "quad" || cmd == "qquad") {
        out += "  ";
      } else if (cmd == "newline") {
        out += '\n';
      } else {
        uint16_t sym = lookupLatexSymbol(cmd);
        if (sym != 0) {
          appendUtf8(out, sym);
        } else {
          // Standard functions like sin, cos, tan, log, ln, lim, max, min, exp -> emit plain name
          out += cmd;
        }
      }
      continue;
    }

    if (c == '^' || c == '_') {
      bool isSup = (c == '^');
      i++;
      String rawArg = readLatexArg(src, i);
      // Special case: ^\circ -> °
      if (isSup && (rawArg == "\\circ" || rawArg == "\\degree")) {
        appendUtf8(out, 0x00B0);
        continue;
      }
      String arg = convertLatexToUnicode(rawArg, depth + 1);
      arg.trim();
      if (!tryConvertScript(arg, isSup, out)) {
        out += isSup ? '^' : '_';
        int cpCount = 0;
        for (int k = 0; k < (int)arg.length(); ) { decodeUtf8Next(arg, k); cpCount++; }
        if (cpCount <= 1) out += arg;
        else out += "(" + arg + ")";
      }
      continue;
    }

    if (c == '{' || c == '}') {
      i++; // Unwrap grouping braces
      continue;
    }

    if (c == '&') {
      out += ' ';
      i++;
      continue;
    }

    // Regular UTF-8 char
    int prev = i;
    decodeUtf8Next(src, i);
    out += src.substring(prev, i);
  }

  return out;
}

// ================= INLINE MARKDOWN + MATH PARSER =================
inline void appendStyledUtf8(std::vector<uint16_t> &cps, std::vector<uint8_t> &sty,
                             const String &utf8, uint8_t styleMask) {
  int idx = 0;
  int n = utf8.length();
  while (idx < n) {
    uint16_t cp = normalizeCodepoint(decodeUtf8Next(utf8, idx));
    if (cp == 0) continue;
    if (cp == '\r') continue;
    if (cp == '\t') cp = ' ';
    cps.push_back(cp);
    sty.push_back(styleMask);
  }
}

// Finds closing single '$' for inline math (avoids matching currency like "$5 and $10")
inline int findInlineMathClose(const String &s, int openPos) {
  int n = s.length();
  if (openPos + 1 >= n || s[openPos + 1] == ' ' || s[openPos + 1] == '$') return -1;
  for (int j = openPos + 1; j < n; j++) {
    if (s[j] == '\\' && j + 1 < n) {
      j++;
      continue;
    }
    if (s[j] == '$') {
      if (s[j - 1] == ' ') return -1;
      if (j + 1 < n && s[j + 1] == '$') return -1;
      return j;
    }
  }
  return -1;
}

inline void parseInlineMarkdown(const String &line, uint8_t baseStyle,
                                std::vector<uint16_t> &cps, std::vector<uint8_t> &sty) {
  int n = line.length();
  int i = 0;
  uint8_t curStyle = baseStyle;

  while (i < n) {
    // Escaped markdown punctuation like \* or \$
    if (line[i] == '\\' && i + 1 < n) {
      char nx = line[i + 1];
      if (nx == '(') {
        int closePos = line.indexOf("\\)", i + 2);
        if (closePos > i + 2) {
          String mathStr = convertLatexToUnicode(line.substring(i + 2, closePos));
          appendStyledUtf8(cps, sty, mathStr, curStyle | STYLE_MATH);
          i = closePos + 2;
          continue;
        }
      } else if (nx == '[') {
        int closePos = line.indexOf("\\]", i + 2);
        if (closePos > i + 2) {
          String mathStr = convertLatexToUnicode(line.substring(i + 2, closePos));
          appendStyledUtf8(cps, sty, mathStr, curStyle | STYLE_MATH);
          i = closePos + 2;
          continue;
        }
      } else if (nx == '*' || nx == '_' || nx == '`' || nx == '$' || nx == '#') {
        cps.push_back((uint16_t)nx);
        sty.push_back(curStyle);
        i += 2;
        continue;
      } else if (isAlpha(nx)) {
        // Bare LaTeX command outside $...$ (some models omit $ delimiters)
        int endCmd = i + 1;
        while (endCmd < n && isAlpha(line[endCmd])) endCmd++;
        String cmd = line.substring(i + 1, endCmd);
        if (cmd == "frac" || cmd == "sqrt" || lookupLatexSymbol(cmd) != 0) {
          int endExpr = endCmd;
          if (cmd == "frac") {
            readLatexArg(line, endExpr);
            readLatexArg(line, endExpr);
          } else if (cmd == "sqrt") {
            readLatexArg(line, endExpr);
          }
          String converted = convertLatexToUnicode(line.substring(i, endExpr));
          appendStyledUtf8(cps, sty, converted, curStyle | STYLE_MATH);
          i = endExpr;
          continue;
        }
      }
    }

    // Inline $$...$$ inside a text line
    if (line[i] == '$' && i + 1 < n && line[i + 1] == '$') {
      int closePos = line.indexOf("$$", i + 2);
      if (closePos > i + 2) {
        String mathStr = convertLatexToUnicode(line.substring(i + 2, closePos));
        appendStyledUtf8(cps, sty, mathStr, curStyle | STYLE_MATH);
        i = closePos + 2;
        continue;
      }
    }

    // Inline $...$ math
    if (line[i] == '$') {
      int closePos = findInlineMathClose(line, i);
      if (closePos > i + 1) {
        String mathStr = convertLatexToUnicode(line.substring(i + 1, closePos));
        appendStyledUtf8(cps, sty, mathStr, curStyle | STYLE_MATH);
        i = closePos + 1;
        continue;
      }
    }

    // Inline `code`
    if (line[i] == '`') {
      int closePos = line.indexOf('`', i + 1);
      if (closePos > i + 1) {
        appendStyledUtf8(cps, sty, line.substring(i + 1, closePos), (curStyle & ~STYLE_MATH) | STYLE_CODE);
        i = closePos + 1;
        continue;
      }
    }

    // Bold **...** or __...__
    if ((line[i] == '*' && i + 1 < n && line[i + 1] == '*') ||
        (line[i] == '_' && i + 1 < n && line[i + 1] == '_')) {
      curStyle ^= STYLE_BOLD;
      i += 2;
      continue;
    }

    // Italic *...* (only when not a lonely operator like "2 * 3")
    if (line[i] == '*') {
      bool opening = !(curStyle & STYLE_ITALIC) && (i + 1 < n && line[i + 1] != ' ');
      bool closing = (curStyle & STYLE_ITALIC) && (i > 0 && line[i - 1] != ' ');
      if (opening || closing) {
        curStyle ^= STYLE_ITALIC;
        i++;
        continue;
      }
    }

    // Markdown link [label](url) -> keep label
    if (line[i] == '[') {
      int rb = line.indexOf("](", i + 1);
      if (rb > i + 1) {
        int rp = line.indexOf(')', rb + 2);
        if (rp > rb + 2) {
          appendStyledUtf8(cps, sty, line.substring(i + 1, rb), curStyle | STYLE_ACCENT);
          i = rp + 1;
          continue;
        }
      }
    }

    // Normal UTF-8 character
    uint16_t cp = normalizeCodepoint(decodeUtf8Next(line, i));
    if (cp == 0) continue;
    cps.push_back(cp);
    sty.push_back(curStyle);
  }
}

// ================= UNICODE + CJK PIXEL-ACCURATE WORD WRAPPER =================
inline void pushWrappedStyledParagraph(std::vector<StyledLine> &out,
                                       const std::vector<uint16_t> &cps,
                                       const std::vector<uint8_t> &sty,
                                       LineKind kind, uint8_t indentPx, int maxWidthPx) {
  int usableW = max(64, maxWidthPx - (int)indentPx);
  int n = (int)cps.size();

  if (n == 0) {
    StyledLine sl;
    sl.kind = kind;
    sl.isFirstOfItem = true;
    sl.indentPx = indentPx;
    out.push_back(std::move(sl));
    return;
  }

  int pos = 0;
  bool first = true;

  while (pos < n) {
    if (!first) {
      while (pos < n && cps[pos] == ' ') pos++;
      if (pos >= n) break;
    }

    // Measure how many codepoints fit within usableW pixels
    int fitEnd = pos;
    int pxW = 0;
    while (fitEnd < n) {
      uint8_t cw = getGlyphWidthPx(cps[fitEnd]);
      if (pxW + cw > usableW && fitEnd > pos) break;
      pxW += cw;
      fitEnd++;
    }

    int take = fitEnd - pos;

    if (fitEnd < n) {
      // Find best break position <= fitEnd (space, CJK boundary, or math operator)
      int breakAt = -1;
      for (int k = fitEnd; k > pos; k--) {
        if (k < n && cps[k] == ' ') {
          breakAt = k;
          break;
        }
        // Allow breaking directly after a CJK character (unless next char is closing CJK punct)
        if (k > pos && isCjkWide(cps[k - 1]) && (k >= n || !isCjkClosingPunct(cps[k]))) {
          breakAt = k;
          break;
        }
        // Allow breaking before a CJK character when transitioning from Latin/digits
        if (k < n && isCjkWide(cps[k]) && !isCjkClosingPunct(cps[k])) {
          breakAt = k;
          break;
        }
      }

      if (breakAt > pos) {
        take = breakAt - pos;
      } else {
        // Fallback: break after math operators / punctuation
        for (int k = fitEnd - 1; k > pos + (fitEnd - pos) / 2; k--) {
          uint16_t ch = cps[k];
          if (ch == ',' || ch == '+' || ch == '-' || ch == '=' || ch == '/') {
            take = (k - pos) + 1;
            break;
          }
        }
      }
    }

    StyledLine sl;
    sl.kind = kind;
    sl.isFirstOfItem = first;
    sl.indentPx = indentPx;
    sl.cps.reserve(take);
    sl.sty.reserve(take);
    for (int k = 0; k < take; k++) {
      sl.cps.push_back(cps[pos + k]);
      sl.sty.push_back(sty[pos + k]);
    }
    while (!sl.cps.empty() && sl.cps.back() == ' ') {
      sl.cps.pop_back();
      sl.sty.pop_back();
    }

    out.push_back(std::move(sl));
    pos += take;
    if (pos < n && cps[pos] == ' ') pos++;
    first = false;
  }
}

// ================= DOCUMENT PARSER (MARKDOWN + LATEX + UTF-8/CJK) =================
inline void prepareRichLines(const String &rawText, std::vector<StyledLine> &out, int maxWidthPx) {
  out.clear();

  String text = rawText;
  text.replace("\r\n", "\n");
  text.replace("\r", "\n");

  bool inCodeBlock = false;
  bool inMathBlock = false;
  String mathAccum;

  int n = text.length();
  int lineStart = 0;

  auto flushMathBlock = [&]() {
    mathAccum.trim();
    if (mathAccum.length() > 0) {
      String converted = convertLatexToUnicode(mathAccum);
      int ms = 0;
      int mn = converted.length();
      while (ms <= mn) {
        int me = converted.indexOf('\n', ms);
        if (me < 0) me = mn;
        String sub = converted.substring(ms, me);
        sub.trim();
        if (sub.length() > 0) {
          std::vector<uint16_t> cps;
          std::vector<uint8_t> sty;
          appendStyledUtf8(cps, sty, sub, STYLE_MATH);
          pushWrappedStyledParagraph(out, cps, sty, LINE_MATH_BLOCK, 6, maxWidthPx - 4);
        }
        ms = me + 1;
        if (me == mn) break;
      }
    }
    mathAccum = "";
  };

  while (lineStart <= n) {
    int lineEnd = text.indexOf('\n', lineStart);
    if (lineEnd < 0) lineEnd = n;
    String rawLine = text.substring(lineStart, lineEnd);
    lineStart = lineEnd + 1;

    String trimmed = rawLine;
    trimmed.trim();

    // 1. Fenced code blocks ```
    if (trimmed.startsWith("```")) {
      inCodeBlock = !inCodeBlock;
      if (lineEnd == n) break;
      continue;
    }
    if (inCodeBlock) {
      std::vector<uint16_t> cps;
      std::vector<uint8_t> sty;
      appendStyledUtf8(cps, sty, rawLine, STYLE_CODE);
      pushWrappedStyledParagraph(out, cps, sty, LINE_CODE_BLOCK, 6, maxWidthPx - 4);
      if (lineEnd == n) break;
      continue;
    }

    // 2. Display math blocks $$...$$ or \[...\]
    if (inMathBlock) {
      if (trimmed == "$$" || trimmed == "\\]") {
        inMathBlock = false;
        flushMathBlock();
      } else if (trimmed.endsWith("$$")) {
        mathAccum += "\n" + trimmed.substring(0, trimmed.length() - 2);
        inMathBlock = false;
        flushMathBlock();
      } else if (trimmed.endsWith("\\]")) {
        mathAccum += "\n" + trimmed.substring(0, trimmed.length() - 2);
        inMathBlock = false;
        flushMathBlock();
      } else {
        if (mathAccum.length() > 0) mathAccum += "\n";
        mathAccum += trimmed;
      }
      if (lineEnd == n) break;
      continue;
    }

    if (trimmed.startsWith("$$") || trimmed.startsWith("\\[")) {
      bool isBracket = trimmed.startsWith("\\[");
      String rest = trimmed.substring(2);
      rest.trim();
      const char *closeTok = isBracket ? "\\]" : "$$";
      int closeIdx = rest.indexOf(closeTok);
      if (closeIdx >= 0) {
        mathAccum = rest.substring(0, closeIdx);
        flushMathBlock();
      } else {
        inMathBlock = true;
        mathAccum = rest;
      }
      if (lineEnd == n) break;
      continue;
    }

    // 3. Empty line (collapse repeated blank lines)
    if (trimmed.length() == 0) {
      if (!out.empty() && !out.back().cps.empty()) {
        StyledLine blank;
        blank.kind = LINE_NORMAL;
        out.push_back(std::move(blank));
      }
      if (lineEnd == n) break;
      continue;
    }

    // 4. Horizontal rule --- / *** / ___
    if (trimmed.length() >= 3) {
      bool isHr = true;
      char ch0 = trimmed[0];
      if (ch0 == '-' || ch0 == '*' || ch0 == '_') {
        for (unsigned int k = 0; k < trimmed.length(); k++) {
          if (trimmed[k] != ch0 && trimmed[k] != ' ') { isHr = false; break; }
        }
      } else {
        isHr = false;
      }
      if (isHr) {
        StyledLine hr;
        hr.kind = LINE_HR;
        out.push_back(std::move(hr));
        if (lineEnd == n) break;
        continue;
      }
    }

    // 5. Headings (# / ## / ###)
    if (trimmed.startsWith("#")) {
      int hashes = 0;
      while (hashes < (int)trimmed.length() && trimmed[hashes] == '#') hashes++;
      if (hashes <= 4 && hashes < (int)trimmed.length() && trimmed[hashes] == ' ') {
        String body = trimmed.substring(hashes + 1);
        body.trim();
        LineKind hk = (hashes == 1) ? LINE_H1 : (hashes == 2 ? LINE_H2 : LINE_H3);
        std::vector<uint16_t> cps;
        std::vector<uint8_t> sty;
        parseInlineMarkdown(body, STYLE_BOLD, cps, sty);
        pushWrappedStyledParagraph(out, cps, sty, hk, 0, maxWidthPx);
        if (lineEnd == n) break;
        continue;
      }
    }

    // 6. Blockquote (> ...)
    if (trimmed.startsWith(">")) {
      String body = trimmed.substring(1);
      body.trim();
      std::vector<uint16_t> cps;
      std::vector<uint8_t> sty;
      parseInlineMarkdown(body, STYLE_NORMAL, cps, sty);
      pushWrappedStyledParagraph(out, cps, sty, LINE_QUOTE, 6, maxWidthPx);
      if (lineEnd == n) break;
      continue;
    }

    // 7. Bullet list (- item, * item, + item, • item)
    if ((trimmed.startsWith("- ") || trimmed.startsWith("* ") || trimmed.startsWith("+ ")) ||
        trimmed.startsWith("\xE2\x80\xA2 ")) {
      int skip = trimmed.startsWith("\xE2\x80\xA2 ") ? 4 : 2;
      String body = trimmed.substring(skip);
      body.trim();
      std::vector<uint16_t> cps;
      std::vector<uint8_t> sty;
      parseInlineMarkdown(body, STYLE_NORMAL, cps, sty);
      pushWrappedStyledParagraph(out, cps, sty, LINE_BULLET, 14, maxWidthPx);
      if (lineEnd == n) break;
      continue;
    }

    // 8. Numbered list (1. item, 2. item) -> highlight number prefix in cyan bold
    int numEnd = 0;
    while (numEnd < (int)trimmed.length() && numEnd < 3 && isDigit(trimmed[numEnd])) numEnd++;
    if (numEnd > 0 && numEnd + 1 < (int)trimmed.length() &&
        (trimmed[numEnd] == '.' || trimmed[numEnd] == ')') && trimmed[numEnd + 1] == ' ') {
      String prefix = trimmed.substring(0, numEnd + 2);
      String body   = trimmed.substring(numEnd + 2);
      std::vector<uint16_t> cps;
      std::vector<uint8_t> sty;
      appendStyledUtf8(cps, sty, prefix, STYLE_BOLD | STYLE_ACCENT);
      parseInlineMarkdown(body, STYLE_NORMAL, cps, sty);
      pushWrappedStyledParagraph(out, cps, sty, LINE_NORMAL, 0, maxWidthPx);
      if (lineEnd == n) break;
      continue;
    }

    // 9. Standard paragraph line
    std::vector<uint16_t> cps;
    std::vector<uint8_t> sty;
    parseInlineMarkdown(trimmed, STYLE_NORMAL, cps, sty);
    pushWrappedStyledParagraph(out, cps, sty, LINE_NORMAL, 0, maxWidthPx);

    if (lineEnd == n) break;
  }

  if (inMathBlock) flushMathBlock();

  if (out.empty()) {
    StyledLine sl;
    appendStyledUtf8(sl.cps, sl.sty, "(No text returned)", STYLE_NORMAL);
    out.push_back(std::move(sl));
  }
}

// ================= FAST CLIPPED UNICODE + CJK GLYPH BLITTER =================
inline uint8_t drawUnicodeGlyph(Arduino_GFX *target, int x, int y, uint16_t cp,
                                uint16_t color, bool bold, int maxY) {
  if (cp == ' ') return UFONT_W;

  // 1. Check narrow 8x14 font (Latin, Russian, Kazakh, Greek, Math, Sub/Sup)
  const uint8_t *narrow = ufontFindGlyph(cp);
  if (narrow) {
    for (int row = 0; row < UFONT_H; row++) {
      int py = y + row;
      if (py < 0 || py >= maxY) continue;
      uint8_t bits = pgm_read_byte(&narrow[row]);
      if (bits == 0) continue;
      if (bold) bits = bits | (bits >> 1);
      for (int col = 0; col < UFONT_W; col++) {
        if (bits & (0x80 >> col)) {
          target->writePixel(x + col, py, color);
        }
      }
    }
    return UFONT_W;
  }

  // 2. Check wide 14x14 CJK font (6,869 SimSun Chinese glyphs + CJK punctuation)
  const uint16_t *wide = cjkFindGlyph(cp);
  if (wide) {
    for (int row = 0; row < CJK_H; row++) {
      int py = y + row;
      if (py < 0 || py >= maxY) continue;
      uint16_t bits = pgm_read_word(&wide[row]);
      if (bits == 0) continue;
      for (int col = 0; col < CJK_W; col++) {
        if (bits & (0x8000 >> col)) {
          target->writePixel(x + col, py, color);
        }
      }
    }
    return CJK_W;
  }

  // 3. Fallback '?' for any truly unsupported symbol
  const uint8_t *q = ufontFindGlyph('?');
  if (q) {
    for (int row = 0; row < UFONT_H; row++) {
      int py = y + row;
      if (py < 0 || py >= maxY) continue;
      uint8_t bits = pgm_read_byte(&q[row]);
      for (int col = 0; col < UFONT_W; col++) {
        if (bits & (0x80 >> col)) target->writePixel(x + col, py, color);
      }
    }
  }
  return UFONT_W;
}

inline void drawRichLines(Arduino_GFX *target, const std::vector<StyledLine> &lines,
                          int scrollInt, int yRevealOffset, int viewportW, int viewportH, int scrollbarX) {
  int firstLine = max(0, (scrollInt - RT_TEXT_TOP_PAD) / RT_LINE_HEIGHT - 1);
  int lastLine  = min((int)lines.size() - 1,
                      (scrollInt + viewportH - RT_TEXT_TOP_PAD) / RT_LINE_HEIGHT + 1);

  for (int i = firstLine; i <= lastLine; i++) {
    const StyledLine &sl = lines[i];
    int y = RT_TEXT_TOP_PAD + i * RT_LINE_HEIGHT - scrollInt + yRevealOffset;
    if (y + RT_LINE_HEIGHT < 0 || y >= viewportH) continue;

    int bandTop = max(0, y - 1);
    int bandBot = min(viewportH, y + RT_LINE_HEIGHT - 1);
    int bandH   = bandBot - bandTop;

    if (sl.kind == LINE_HR) {
      int midY = y + RT_LINE_HEIGHT / 2;
      if (midY >= 0 && midY < viewportH) {
        target->drawFastHLine(RT_TEXT_LEFT_PAD, midY, scrollbarX - RT_TEXT_LEFT_PAD - 6, RT_COL_BORDER);
      }
      continue;
    }

    if ((sl.kind == LINE_MATH_BLOCK || sl.kind == LINE_CODE_BLOCK) && bandH > 0) {
      int boxW = scrollbarX - RT_TEXT_LEFT_PAD - 4;
      target->fillRect(RT_TEXT_LEFT_PAD, bandTop, boxW, bandH, RT_COL_CARD);
      uint16_t barCol = (sl.kind == LINE_MATH_BLOCK) ? RT_COL_MATH : RT_COL_MINT;
      target->fillRect(RT_TEXT_LEFT_PAD, bandTop, 2, bandH, barCol);
    } else if (sl.kind == LINE_QUOTE && bandH > 0) {
      target->fillRect(RT_TEXT_LEFT_PAD, bandTop, 2, bandH, RT_COL_ACCENT);
    } else if (sl.kind == LINE_BULLET && sl.isFirstOfItem) {
      int dotY = y + 7;
      if (dotY >= 2 && dotY < viewportH - 2) {
        target->fillCircle(RT_TEXT_LEFT_PAD + 5, dotY, 2, RT_COL_ACCENT);
      }
    }

    int x = RT_TEXT_LEFT_PAD + sl.indentPx;

    for (size_t k = 0; k < sl.cps.size(); k++) {
      uint16_t cp = sl.cps[k];
      uint8_t  st = sl.sty[k];
      uint8_t  gw = getGlyphWidthPx(cp);
      if (x + gw > scrollbarX - 2) break;

      bool isBold = (st & STYLE_BOLD) != 0;
      uint16_t col = RT_COL_TEXT;

      if (sl.kind == LINE_H1 || sl.kind == LINE_H2) {
        col = RT_COL_ACCENT;
        isBold = true;
      } else if (sl.kind == LINE_H3) {
        col = RT_COL_MINT;
        isBold = true;
      } else if (sl.kind == LINE_MATH_BLOCK || (st & STYLE_MATH)) {
        col = RT_COL_MATH;
      } else if (sl.kind == LINE_CODE_BLOCK || (st & STYLE_CODE)) {
        col = RT_COL_MINT;
      } else if (st & STYLE_ACCENT) {
        col = RT_COL_ACCENT;
      } else if (sl.kind == LINE_QUOTE) {
        col = RT_COL_QUOTE;
      } else if (st & STYLE_ITALIC) {
        col = RT_COL_ITALIC;
      }

      if ((st & STYLE_CODE) && sl.kind != LINE_CODE_BLOCK && bandH > 0) {
        target->fillRect(x, bandTop, gw, bandH, RT_COL_CODE_BG);
      }

      drawUnicodeGlyph(target, x, y, cp, col, isBold, viewportH);
      x += gw;
    }

    if (sl.kind == LINE_H1) {
      int ulY = y + UFONT_H;
      if (ulY >= 0 && ulY < viewportH) {
        target->drawFastHLine(RT_TEXT_LEFT_PAD, ulY, scrollbarX - RT_TEXT_LEFT_PAD - 6, RT_COL_BORDER);
      }
    }
  }
}

#endif // RICH_TEXT_ENGINE_H
