#pragma once

#include <string_view>

namespace luciole {
  namespace detail {
    struct ContentTypeGlyphMapping {
      std::string_view contentType;
      std::string_view glyph;
    };
    // Tabler file glyphs cover most types; book, movie, package and photo are the deliberate exceptions.
    inline constexpr ContentTypeGlyphMapping kContentTypeGlyphs[] = {
        {"text/plain", "file-type-txt"},
        {"text/markdown", "file-text"},
        {"text/html", "file-type-html"},
        {"text/css", "file-type-css"},
        {"text/csv", "file-type-csv"},
        {"application/xml", "file-type-xml"},
        {"application/yaml", "file-code"},
        {"application/toml", "file-code"},
        {"text/x-tex", "file-typography"},
        {"text/x-patch", "file-diff"},
        {"text/vcard", "file-description"},
        {"message/rfc822", "file-description"},
        {"application/rtf", "file-description"},
        {"application/x-desktop", "file-settings"},
        {"text/x-nix", "file-code"},
        {"text/x-makefile", "file-code"},
        {"text/x-cmake", "file-code"},
        {"text/x-meson", "file-code"},
        {"text/x-python", "file-code"},
        {"text/x-csrc", "file-code"},
        {"text/x-chdr", "file-code"},
        {"text/x-c++src", "file-code"},
        {"text/x-c++hdr", "file-code"},
        {"text/x-java", "file-code"},
        {"text/x-go", "file-code"},
        {"text/x-csharp", "file-code"},
        {"text/x-lua", "file-code"},
        {"text/javascript", "file-type-js"},
        {"application/ecmascript", "file-type-js"},
        {"application/typescript", "file-type-ts"},
        {"text/rust", "file-type-rs"},
        {"application/x-php", "file-type-php"},
        {"application/sql", "file-type-sql"},
        {"application/pdf", "file-type-pdf"},
        {"application/msword", "file-type-doc"},
        {"application/epub+zip", "book"},
        {"application/x-mobipocket-ebook", "book"},
        {"image/png", "file-type-png"},
        {"image/jpeg", "file-type-jpg"},
        {"image/svg+xml", "file-type-svg"},
        {"image/bmp", "file-type-bmp"},
        {"application/illustrator", "file-ai"},
        {"application/postscript", "file-ai"},
        {"image/x-eps", "file-ai"},
        {"application/zip", "file-type-zip"},
        {"application/vnd.sqlite3", "file-database"},
        {"application/vnd.dbf", "file-database"},
        {"application/x-hdf", "file-database"},
        {"application/x-netcdf", "file-database"},
        {"application/vnd.apache.parquet", "file-database"},
        {"application/pkix-cert", "file-certificate"},
        {"application/pgp-keys", "file-certificate"},
        {"application/pgp-signature", "file-certificate"},
        {"application/x-pkcs12", "file-certificate"},
        {"application/x-pkcs7-certificates", "file-certificate"},
        {"application/x-blender", "file-3d"},
        {"application/vnd.debian.binary-package", "package"},
        {"application/x-rpm", "package"},
        {"application/vnd.android.package-archive", "package"},
        {"application/vnd.flatpak", "package"},
        {"application/vnd.flatpak.ref", "package"},
        {"application/vnd.flatpak.repo", "package"},
    };
    struct GenericIconGlyphMapping {
      std::string_view iconName;
      std::string_view glyph;
    };
    // GIO generic icon names cover unlisted categories; the media-type prefixes stay as the last fallback.
    inline constexpr GenericIconGlyphMapping kGenericIconGlyphs[] = {
        {"text-x-generic", "file-text"},
        {"text-x-script", "file-code"},
        {"image-x-generic", "photo"},
        {"audio-x-generic", "file-music"},
        {"video-x-generic", "movie"},
        {"font-x-generic", "file-typography"},
        {"model-x-generic", "file-3d"},
        {"text-html", "file-type-html"},
        {"package-x-generic", "file-zip"},
        {"x-office-document", "file-word"},
        {"x-office-spreadsheet", "file-spreadsheet"},
        {"x-office-presentation", "file-type-ppt"},
        {"x-office-drawing", "file-ai"},
        {"x-office-calendar", "file-time"},
        {"x-office-address-book", "file-description"},
        {"media-optical", "file-zip"},
        {"application-x-executable", "file-code"},
    };
  } // namespace detail

  // Maps a GIO generic icon name to a shared glyph; empty when the name is not covered.
  constexpr std::string_view genericIconGlyph(std::string_view genericIconName) {
    for (const auto& mapping : detail::kGenericIconGlyphs) {
      if (mapping.iconName == genericIconName) {
        return mapping.glyph;
      }
    }
    return {};
  }

  // Exact MIME types, office families and 3D models win, since GIO files those under generic office or image icons;
  // the generic icon name covers the rest, then media-type prefixes. Unknown types use file-unknown.
  constexpr std::string_view contentTypeGlyph(std::string_view contentType, std::string_view genericIconName) {
    for (const auto& mapping : detail::kContentTypeGlyphs) {
      if (mapping.contentType == contentType) {
        return mapping.glyph;
      }
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.wordprocessingml.")) {
      return "file-type-docx";
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.spreadsheetml.")) {
      return "file-spreadsheet";
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.presentationml.")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.ms-word")) {
      return "file-type-doc";
    }
    if (contentType.starts_with("application/vnd.ms-excel")) {
      return "file-type-xls";
    }
    if (contentType.starts_with("application/vnd.ms-powerpoint")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.text")) {
      return "file-word";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.spreadsheet")) {
      return "file-spreadsheet";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.presentation")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.graphics")) {
      return "file-ai";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.database")) {
      return "file-database";
    }
    if (contentType.starts_with("model/")) {
      return "file-3d";
    }
    if (const auto generic = genericIconGlyph(genericIconName); !generic.empty()) {
      return generic;
    }
    if (contentType.starts_with("text/")) {
      return "file-text";
    }
    if (contentType.starts_with("image/")) {
      return "photo";
    }
    if (contentType.starts_with("audio/")) {
      return "file-music";
    }
    if (contentType.starts_with("video/")) {
      return "movie";
    }
    if (contentType.starts_with("font/")
        || contentType.starts_with("application/font-")
        || contentType.starts_with("application/x-font-")) {
      return "file-typography";
    }
    return "file-unknown";
  }
} // namespace luciole
