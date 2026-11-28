// ================= Jessper · library/MiniXml.h =================
// Parser XML mínimo y tolerante (sin dependencias) para el XML interno de Kontakt 1–4.1.
// Soporta: elementos, atributos, autocierre, <?…?>, <!-- -->, <![CDATA[…]]>, <!DOCTYPE>,
// entidades básicas y numéricas. Ignora el texto entre etiquetas (Kontakt no lo usa).
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jl {

struct XmlNode {
  std::string tag;                                       // tal cual
  std::vector<std::pair<std::string, std::string>> attrs;
  std::vector<std::unique_ptr<XmlNode>> kids;
  XmlNode* parent = nullptr;

  const std::string* attr(const std::string& k) const {
    for (auto& a : attrs) if (a.first == k) return &a.second;
    return nullptr;
  }
};

// Devuelve la raíz sintética (tag vacío) con los elementos de primer nivel como hijos.
std::unique_ptr<XmlNode> parseXml(const std::string& text, std::string& err);

}  // namespace jl
