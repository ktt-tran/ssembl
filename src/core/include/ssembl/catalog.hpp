// ssembl core: catalog helpers shared by the CLI and the desktop app (FR-CAT).
#pragma once

#include <optional>
#include <string>

#include "ssembl/database.hpp"

namespace ssembl {

/// Headline "bigger is better" number for sorting a category by performance.
double partScore(const PartBase& p, Category c);
/// One-line spec summary for list views.
std::string keySpecs(const PartBase& p, Category c);
/// Parses "cpu", "gpus", "ram", "board" and similar.
std::optional<Category> categoryFromString(std::string s);
/// Finds which category a part id belongs to.
std::optional<Category> categoryOf(const Database& db, const std::string& id);

}  // namespace ssembl
