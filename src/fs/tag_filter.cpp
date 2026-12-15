#include "fs/tag_filter.h"

#include "fs/name_matching.h"

#include <algorithm>
#include <cctype>
#include <ranges>
#include <utility>

namespace {
  bool isAsciiSpace(char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r'; }

  std::string_view trimSpaces(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\n\r");
    if (first == std::string_view::npos) {
      return {};
    }
    const auto last = text.find_last_not_of(" \t\n\r");
    return text.substr(first, last - first + 1);
  }

  bool startsWithAsciiCaseInsensitive(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
      return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
      if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) {
        return false;
      }
    }
    return true;
  }

  void appendUnique(std::vector<std::string>& target, std::string value) {
    if (!value.empty() && !std::ranges::contains(target, value)) {
      target.push_back(std::move(value));
    }
  }
} // namespace

std::vector<std::string_view> luciole::splitFileTags(std::string_view fileTags) {
  std::vector<std::string_view> tags;
  if (fileTags.empty()) {
    return tags;
  }
  for (const auto part : std::views::split(fileTags, ',')) {
    const auto trimmed = trimSpaces(std::string_view(part));
    if (!trimmed.empty()) {
      tags.push_back(trimmed);
    }
  }
  return tags;
}

luciole::ParsedSearchQuery luciole::parseSearchQuery(std::string_view query) {
  ParsedSearchQuery result;
  std::string rawName;
  std::size_t segmentStart = 0;
  bool foundTagToken = false;

  const auto appendSegment = [&](std::size_t end) {
    const auto slice = trimSpaces(query.substr(segmentStart, end - segmentStart));
    if (!slice.empty()) {
      if (!rawName.empty()) {
        rawName.push_back(' ');
      }
      rawName.append(slice);
    }
  };

  const auto addTagValue = [&](std::string_view raw, bool negated) {
    const auto trimmed = trimSpaces(raw);
    if (trimmed.empty() || trimmed == "*") {
      if (negated) {
        result.requireUntagged = true;
      } else {
        result.requireAnyTag = true;
      }
      return;
    }
    auto folded = foldedDisplayText(std::string(trimmed));
    appendUnique(negated ? result.excludeTags : result.includeTags, std::move(folded));
  };

  for (std::size_t i = 0; i < query.size();) {
    const bool atBoundary = i == 0 || isAsciiSpace(query[i - 1]);
    if (!atBoundary) {
      ++i;
      continue;
    }
    const auto tail = query.substr(i);
    bool negated = false;
    std::size_t prefixLen = 0;
    if (startsWithAsciiCaseInsensitive(tail, "-tag:")) {
      negated = true;
      prefixLen = 5;
    } else if (startsWithAsciiCaseInsensitive(tail, "tag:")) {
      prefixLen = 4;
    } else {
      ++i;
      continue;
    }

    foundTagToken = true;
    appendSegment(i);
    i += prefixLen;
    if (i < query.size() && query[i] == '"') {
      ++i;
      const auto close = query.find('"', i);
      const auto valueEnd = close == std::string_view::npos ? query.size() : close;
      addTagValue(query.substr(i, valueEnd - i), negated);
      i = close == std::string_view::npos ? query.size() : close + 1;
    } else {
      const auto tokenStart = i;
      while (i < query.size() && !isAsciiSpace(query[i])) {
        ++i;
      }
      const auto payload = query.substr(tokenStart, i - tokenStart);
      if (payload.empty()) {
        addTagValue({}, negated);
      } else {
        bool addedPiece = false;
        for (const auto part : std::views::split(payload, ',')) {
          const auto piece = trimSpaces(std::string_view(part));
          if (!piece.empty()) {
            addTagValue(piece, negated);
            addedPiece = true;
          }
        }
        if (!addedPiece) {
          addTagValue({}, negated);
        }
      }
    }
    segmentStart = i;
  }

  if (!foundTagToken) {
    result.nameText = foldedDisplayText(std::string(query));
    return result;
  }
  appendSegment(query.size());
  result.nameText = rawName.empty() ? std::string{} : foldedDisplayText(rawName);
  return result;
}

std::vector<std::string> luciole::foldTagNames(std::span<const std::string> tags) {
  std::vector<std::string> folded;
  folded.reserve(tags.size());
  for (const auto& tag : tags) {
    const auto trimmed = trimSpaces(tag);
    if (!trimmed.empty()) {
      appendUnique(folded, foldedDisplayText(std::string(trimmed)));
    }
  }
  return folded;
}

bool luciole::matchesTagConstraints(
    std::string_view fileTags, std::span<const std::string> foldedIncludeTags, bool untaggedOnly,
    const ParsedSearchQuery& parsedQuery
) {
  if (foldedIncludeTags.empty() && !untaggedOnly && !parsedQuery.hasTagTerms()) {
    return true;
  }
  const auto rawTags = splitFileTags(fileTags);
  if (rawTags.empty()) {
    return !parsedQuery.requireAnyTag && foldedIncludeTags.empty() && parsedQuery.includeTags.empty();
  }
  if (untaggedOnly || parsedQuery.requireUntagged) {
    return false;
  }
  std::vector<std::string> entryTags;
  entryTags.reserve(rawTags.size());
  for (const auto tag : rawTags) {
    entryTags.push_back(foldedDisplayText(std::string(tag)));
  }
  for (const auto& required : foldedIncludeTags) {
    if (!std::ranges::contains(entryTags, required)) {
      return false;
    }
  }
  for (const auto& required : parsedQuery.includeTags) {
    if (!std::ranges::contains(entryTags, required)) {
      return false;
    }
  }
  for (const auto& excluded : parsedQuery.excludeTags) {
    if (std::ranges::contains(entryTags, excluded)) {
      return false;
    }
  }
  return true;
}

std::string luciole::formatTagList(std::span<const std::string> tags) {
  std::string joined;
  for (const auto& tag : tags) {
    if (!joined.empty()) {
      joined += ", ";
    }
    joined += tag;
  }
  return joined;
}
