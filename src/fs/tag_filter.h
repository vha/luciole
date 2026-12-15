#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luciole {
  struct ParsedSearchQuery {
    std::string nameText;
    std::vector<std::string> includeTags;
    std::vector<std::string> excludeTags;
    bool requireAnyTag = false;
    bool requireUntagged = false;

    bool hasTagTerms() const noexcept {
      return requireAnyTag || requireUntagged || !includeTags.empty() || !excludeTags.empty();
    }
    bool empty() const noexcept { return nameText.empty() && !hasTagTerms(); }
    bool operator==(const ParsedSearchQuery&) const = default;
  };

  std::vector<std::string_view> splitFileTags(std::string_view fileTags);
  ParsedSearchQuery parseSearchQuery(std::string_view query);
  std::vector<std::string> foldTagNames(std::span<const std::string> tags);
  bool matchesTagConstraints(
      std::string_view fileTags, std::span<const std::string> foldedIncludeTags, bool untaggedOnly,
      const ParsedSearchQuery& parsedQuery = {}
  );
  std::string formatTagList(std::span<const std::string> tags);
} // namespace luciole
