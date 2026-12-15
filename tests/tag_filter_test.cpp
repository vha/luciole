#include "fs/tag_filter.h"
#include "test_check.h"

#include <exception>
#include <print>
#include <string>
#include <vector>

namespace {
  void testSplitAndFormat() {
    TEST_CHECK(luciole::splitFileTags("").empty());
    TEST_CHECK(luciole::splitFileTags(" , , ").empty());
    const auto tags = luciole::splitFileTags("00,  café , to review, ,keep");
    TEST_CHECK((tags == std::vector<std::string_view>{"00", "café", "to review", "keep"}));

    const std::vector<std::string> list{"00", "keep", "to review"};
    TEST_CHECK(luciole::formatTagList(list) == "00, keep, to review");
    TEST_CHECK(luciole::formatTagList({}).empty());
  }

  void testParseSearchQuery() {
    {
      const auto plain = luciole::parseSearchQuery("  Vacation  2026  ");
      TEST_CHECK(plain.nameText == "  vacation  2026  ");
      TEST_CHECK(!plain.hasTagTerms());
      TEST_CHECK(!plain.empty());
    }
    {
      const auto colonInName = luciole::parseSearchQuery("vintage:photo");
      TEST_CHECK(colonInName.nameText == "vintage:photo");
      TEST_CHECK(!colonInName.hasTagTerms());
    }
    {
      const auto midWord = luciole::parseSearchQuery("a:tag:00");
      TEST_CHECK(midWord.nameText == "a:tag:00");
      TEST_CHECK(!midWord.hasTagTerms());
    }
    {
      const auto single = luciole::parseSearchQuery("tag:00");
      TEST_CHECK(single.nameText.empty());
      TEST_CHECK((single.includeTags == std::vector<std::string>{"00"}));
      TEST_CHECK(single.excludeTags.empty() && !single.requireAnyTag && !single.requireUntagged);
    }
    {
      const auto caseFold = luciole::parseSearchQuery("TAG:Work,CAFÉ,work");
      TEST_CHECK(caseFold.nameText.empty());
      TEST_CHECK((caseFold.includeTags == std::vector<std::string>{"work", "café"}));
    }
    {
      const auto quoted = luciole::parseSearchQuery("vacation  tag:\"to review\"  -TAG:WIP");
      TEST_CHECK(quoted.nameText == "vacation");
      TEST_CHECK((quoted.includeTags == std::vector<std::string>{"to review"}));
      TEST_CHECK((quoted.excludeTags == std::vector<std::string>{"wip"}));
    }
    {
      const auto unterminatedQuote = luciole::parseSearchQuery("tag:\"to review");
      TEST_CHECK((unterminatedQuote.includeTags == std::vector<std::string>{"to review"}));
      TEST_CHECK(unterminatedQuote.nameText.empty());
    }
    {
      const auto any = luciole::parseSearchQuery("tag:*");
      TEST_CHECK(any.requireAnyTag && !any.requireUntagged && any.includeTags.empty());
      const auto partial = luciole::parseSearchQuery("tag:");
      TEST_CHECK(partial.requireAnyTag && !partial.requireUntagged);
      const auto commaOnly = luciole::parseSearchQuery("tag:,");
      TEST_CHECK(commaOnly.requireAnyTag && !commaOnly.requireUntagged);
    }
    {
      const auto untagged = luciole::parseSearchQuery("-tag:*");
      TEST_CHECK(untagged.requireUntagged && !untagged.requireAnyTag && untagged.excludeTags.empty());
      const auto partialUntagged = luciole::parseSearchQuery("-tag:");
      TEST_CHECK(partialUntagged.requireUntagged && !partialUntagged.requireAnyTag);
    }
    {
      const auto mixed = luciole::parseSearchQuery("clip  tag:00  -tag:draft  2026");
      TEST_CHECK(mixed.nameText == "clip 2026");
      TEST_CHECK((mixed.includeTags == std::vector<std::string>{"00"}));
      TEST_CHECK((mixed.excludeTags == std::vector<std::string>{"draft"}));
    }
  }

  void testMatchesTagConstraints() {
    const std::vector<std::string> emptyInclude;
    TEST_CHECK(luciole::matchesTagConstraints("", emptyInclude, false));
    TEST_CHECK(luciole::matchesTagConstraints("00", emptyInclude, false));

    const std::vector<std::string> rawTags{"  00  ", "CAFE\u0301", "00"};
    const auto folded = luciole::foldTagNames(rawTags);
    TEST_CHECK((folded == std::vector<std::string>{"00", "café"}));

    const std::vector<std::string> zeroOnly{"00"};
    TEST_CHECK(luciole::matchesTagConstraints("00, café", zeroOnly, false));
    TEST_CHECK(!luciole::matchesTagConstraints("001, café", zeroOnly, false));
    TEST_CHECK(!luciole::matchesTagConstraints("", zeroOnly, false));

    TEST_CHECK(luciole::matchesTagConstraints("00, CAFÉ", folded, false));
    TEST_CHECK(!luciole::matchesTagConstraints("00", folded, false));

    TEST_CHECK(luciole::matchesTagConstraints("", emptyInclude, true));
    TEST_CHECK(!luciole::matchesTagConstraints("00", emptyInclude, true));

    const auto qAny = luciole::parseSearchQuery("tag:*");
    TEST_CHECK(luciole::matchesTagConstraints("keep", emptyInclude, false, qAny));
    TEST_CHECK(!luciole::matchesTagConstraints("", emptyInclude, false, qAny));

    const auto qExclude = luciole::parseSearchQuery("tag:00 -tag:wip");
    TEST_CHECK(luciole::matchesTagConstraints("00, keep", emptyInclude, false, qExclude));
    TEST_CHECK(!luciole::matchesTagConstraints("00, wip", emptyInclude, false, qExclude));
    TEST_CHECK(!luciole::matchesTagConstraints("keep", emptyInclude, false, qExclude));

    const auto qCombined = luciole::parseSearchQuery("tag:keep");
    TEST_CHECK(luciole::matchesTagConstraints("00, keep", zeroOnly, false, qCombined));
    TEST_CHECK(!luciole::matchesTagConstraints("00", zeroOnly, false, qCombined));
    TEST_CHECK(!luciole::matchesTagConstraints("keep", zeroOnly, false, qCombined));

    const auto contradictory = luciole::parseSearchQuery("tag:00 -tag:*");
    TEST_CHECK(!luciole::matchesTagConstraints("00", emptyInclude, false, contradictory));
    TEST_CHECK(!luciole::matchesTagConstraints("", emptyInclude, false, contradictory));
  }
} // namespace

int main() {
  try {
    testSplitAndFormat();
    testParseSearchQuery();
    testMatchesTagConstraints();
    std::println("tag filter checks passed");
    return 0;
  } catch (const std::exception& error) {
    std::println(stderr, "tag filter test: {}", error.what());
    return 1;
  }
}
