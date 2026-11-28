// ================= Jessper · library/MiniXml.cpp =================
#include "MiniXml.h"

#include <cstdlib>
#include <cstring>

namespace jl {
namespace {

void appendUtf8(std::string& o, unsigned cp) {
  if (cp < 0x80) o += static_cast<char>(cp);
  else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
  else if (cp < 0x10000) { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
  else { o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
}

std::string decodeEntities(const std::string& s) {
  if (s.find('&') == std::string::npos) return s;
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') { o += s[i]; continue; }
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) { o += s[i]; continue; }
    const std::string e = s.substr(i + 1, semi - i - 1);
    if (e == "amp") o += '&';
    else if (e == "lt") o += '<';
    else if (e == "gt") o += '>';
    else if (e == "quot") o += '"';
    else if (e == "apos") o += '\'';
    else if (!e.empty() && e[0] == '#') {
      const unsigned cp = static_cast<unsigned>(e.size() > 1 && (e[1] == 'x' || e[1] == 'X') ? std::strtoul(e.c_str() + 2, nullptr, 16)
                                                                                            : std::strtoul(e.c_str() + 1, nullptr, 10));
      appendUtf8(o, cp);
    } else { o += s.substr(i, semi - i + 1); }
    i = semi;
  }
  return o;
}

inline bool isNameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':' ||
         static_cast<unsigned char>(c) >= 0x80;
}
inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

}  // namespace

std::unique_ptr<XmlNode> parseXml(const std::string& t, std::string& err) {
  auto root = std::make_unique<XmlNode>();
  XmlNode* cur = root.get();
  size_t i = 0;
  const size_t n = t.size();
  while (i < n) {
    const size_t lt = t.find('<', i);
    if (lt == std::string::npos) break;
    i = lt + 1;
    if (i >= n) break;
    if (t.compare(i, 3, "!--") == 0) { const size_t e = t.find("-->", i); i = e == std::string::npos ? n : e + 3; continue; }
    if (t.compare(i, 8, "![CDATA[") == 0) { const size_t e = t.find("]]>", i); i = e == std::string::npos ? n : e + 3; continue; }
    if (t[i] == '?' || t[i] == '!') { const size_t e = t.find('>', i); i = e == std::string::npos ? n : e + 1; continue; }
    if (t[i] == '/') {                                    // cierre: sube hasta el ancestro con ese tag
      size_t j = i + 1;
      while (j < n && isNameChar(t[j])) ++j;
      const std::string tag = t.substr(i + 1, j - i - 1);
      for (XmlNode* p = cur; p && p != root.get(); p = p->parent)
        if (p->tag == tag) { cur = p->parent; break; }
      const size_t e = t.find('>', j);
      i = e == std::string::npos ? n : e + 1;
      continue;
    }
    size_t j = i;
    while (j < n && isNameChar(t[j])) ++j;
    if (j == i) continue;                                 // '<' suelto
    auto node = std::make_unique<XmlNode>();
    node->tag = t.substr(i, j - i);
    node->parent = cur;
    bool selfClose = false;
    while (j < n) {
      while (j < n && isSpace(t[j])) ++j;
      if (j >= n) break;
      if (t[j] == '/') { selfClose = true; ++j; continue; }
      if (t[j] == '>') { ++j; break; }
      size_t k = j;
      while (k < n && isNameChar(t[k])) ++k;
      if (k == j) { ++j; continue; }
      std::string name = t.substr(j, k - j), val;
      j = k;
      while (j < n && isSpace(t[j])) ++j;
      if (j < n && t[j] == '=') {
        ++j;
        while (j < n && isSpace(t[j])) ++j;
        if (j < n && (t[j] == '"' || t[j] == '\'')) {
          const char q = t[j];
          const size_t e = t.find(q, j + 1);
          val = t.substr(j + 1, (e == std::string::npos ? n : e) - j - 1);
          j = e == std::string::npos ? n : e + 1;
        } else {
          size_t e = j;
          while (e < n && !isSpace(t[e]) && t[e] != '>' && t[e] != '/') ++e;
          val = t.substr(j, e - j);
          j = e;
        }
      }
      node->attrs.emplace_back(std::move(name), decodeEntities(val));
    }
    i = j;
    XmlNode* raw = node.get();
    cur->kids.push_back(std::move(node));
    if (!selfClose) cur = raw;
  }
  if (root->kids.empty()) err = "XML vacío o ilegible";
  return root;
}

}  // namespace jl
