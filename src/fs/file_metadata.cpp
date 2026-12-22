#include "fs/file_metadata.h"

#include "fs/gio_interop.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <format>
#include <ranges>
#include <string_view>
#include <sys/xattr.h>

std::string luciole::readFileTags(const std::string& path) {
  constexpr auto attribute = "user.xdg.tags";
  const auto size = ::lgetxattr(path.c_str(), attribute, nullptr, 0);
  if (size <= 0 || size > 65536) {
    return {};
  }
  std::string bytes(static_cast<std::size_t>(size), '\0');
  const auto length = ::lgetxattr(path.c_str(), attribute, bytes.data(), bytes.size());
  if (length <= 0) {
    return {};
  }
  bytes.resize(static_cast<std::size_t>(length));
  std::ranges::replace_if(bytes, [](char byte) { return g_ascii_iscntrl(byte) != FALSE; }, ' ');
  const GString text(g_utf8_make_valid(bytes.data(), length));

  std::string tags;
  for (const auto part : std::views::split(std::string_view(text.get()), ',')) {
    const std::string_view tag(part);
    const auto first = tag.find_first_not_of(' ');
    if (first == std::string_view::npos) {
      continue;
    }
    if (!tags.empty()) {
      tags += ", ";
    }
    tags += tag.substr(first, tag.find_last_not_of(' ') - first + 1);
  }
  return tags;
}

luciole::InternedText luciole::readContentType(GFileInfo* info) {
  for (const auto* attribute : {G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE}) {
    const char* value = infoString(info, attribute);
    if (value != nullptr && *value != '\0' && g_utf8_validate(value, -1, nullptr)) {
      return InternedText(value);
    }
  }
  return {};
}

std::string luciole::ChangeRevision::text() const { return std::format("{}:{}", seconds, nanoseconds); }

std::optional<luciole::ChangeRevision> luciole::readChangeRevision(GFileInfo* info) {
  const auto seconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_CHANGED);
  if (!seconds) {
    return std::nullopt;
  }
  auto nanos = infoUint32(info, "time::changed-nsec");
  if (!nanos) {
    nanos = infoUint32(info, G_FILE_ATTRIBUTE_TIME_CHANGED_USEC).value_or(0) * 1000U;
  }
  return ChangeRevision{.seconds = *seconds, .nanoseconds = *nanos};
}

std::string luciole::fileTypeDescription(FileType type, bool symlink, InternedText contentType) {
  if (symlink || type == FileType::Symlink) {
    return i18n::tr("properties.kind.link");
  }
  switch (type) {
  case FileType::Directory:
    return i18n::tr("properties.kind.folder");
  case FileType::Special:
    return i18n::tr("properties.kind.special");
  case FileType::Shortcut:
    return i18n::tr("properties.kind.shortcut");
  case FileType::Mountable:
    return i18n::tr("properties.kind.mount");
  case FileType::Regular:
    if (contentType && !g_content_type_is_unknown(contentType->c_str())) {
      const GString description(g_content_type_get_description(contentType->c_str()));
      return description && *description ? description.get() : *contentType;
    }
    return i18n::tr("properties.kind.file");
  default:
    return i18n::tr("common.unknown");
  }
}

bool luciole::contentTypeIsText(const std::string& contentType) {
  if (contentType.starts_with("image/") || contentType.starts_with("video/") || contentType.starts_with("audio/")) {
    return false;
  }
  return !contentType.empty()
      && (contentType.starts_with("text/")
          || g_content_type_is_a(contentType.c_str(), "text/plain")
          // Retain the existing Nix-provider spelling even when absent from the installed MIME database.
          || contentType == "application/x-nix");
}

luciole::ContentTypeGuess luciole::guessContentType(const std::string& name) {
  const GString type(g_content_type_guess(name.c_str(), nullptr, 0, nullptr));
  if (!type) {
    return {};
  }
  ContentTypeGuess guess;
  guess.mime = type.get();
  const GString generic(g_content_type_get_generic_icon_name(type.get()));
  if (generic) {
    guess.genericIconName = generic.get();
  }
  return guess;
}

luciole::FileAccess luciole::readFileAccess(GFileInfo* info) {
  return {
      .read = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_READ),
      .write = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE),
      .execute = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE),
      .rename = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME),
      .trash = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH),
      .remove = infoBoolean(info, G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE)
  };
}

luciole::FilesystemInfo luciole::readFilesystemInfo(GFileInfo* info) {
  FilesystemInfo result{
      .readOnly = infoBoolean(info, G_FILE_ATTRIBUTE_FILESYSTEM_READONLY),
      .remote = infoBoolean(info, G_FILE_ATTRIBUTE_FILESYSTEM_REMOTE),
      .type = std::nullopt
  };
  if (const char* type = infoString(info, G_FILE_ATTRIBUTE_FILESYSTEM_TYPE)) {
    result.type = type;
  }
  result.freeBytes = infoUint64(info, G_FILE_ATTRIBUTE_FILESYSTEM_FREE);
  return result;
}

std::optional<luciole::FileIdentity> luciole::readFileIdentity(GFileInfo* info) {
  const char* filesystem = infoString(info, G_FILE_ATTRIBUTE_ID_FILESYSTEM);
  const char* file = infoString(info, G_FILE_ATTRIBUTE_ID_FILE);
  if (!filesystem || !*filesystem || !file || !*file) {
    return std::nullopt;
  }
  return FileIdentity{filesystem, file};
}

luciole::EntryMetadata luciole::readEntryMetadata(GFileInfo* info) {
  EntryMetadata result;
  const auto text = [&](const char* key) -> InternedText {
    const char* value = infoString(info, key);
    if (!value || !*value || !g_utf8_validate(value, -1, nullptr)) {
      return {};
    }
    return InternedText(value);
  };
  result.accessedSeconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_ACCESS);
  result.createdSeconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_CREATED);
  result.owner = text(G_FILE_ATTRIBUTE_OWNER_USER);
  result.group = text(G_FILE_ATTRIBUTE_OWNER_GROUP);
  if (const auto mode = infoUint32(info, G_FILE_ATTRIBUTE_UNIX_MODE)) {
    result.mode = *mode & 07777U;
  }
  return result;
}
