#include "model/content_type_glyph.h"
#include "render/text/glyph_registry.h"
#include "test_check.h"

#include <print>
#include <string_view>

namespace {
  // Generic icon names are what GIO reports with shared-mime-info 2.5.
  struct Case {
    std::string_view contentType;
    std::string_view genericIconName;
    std::string_view glyph;
  };
  constexpr Case kCases[] = {
      {"text/plain", "text-x-generic", "file-type-txt"},
      {"text/markdown", "x-office-document", "file-text"},
      {"text/html", "text-x-generic", "file-type-html"},
      {"text/css", "text-x-generic", "file-type-css"},
      {"text/csv", "x-office-spreadsheet", "file-type-csv"},
      {"application/xml", "text-html", "file-type-xml"},
      {"application/json", "text-x-script", "file-code"},
      {"text/javascript", "text-x-script", "file-type-js"},
      {"application/typescript", "text-x-script", "file-type-ts"},
      {"text/rust", "text-x-generic", "file-type-rs"},
      {"application/x-php", "text-x-script", "file-type-php"},
      {"application/sql", "application-x-generic", "file-type-sql"},
      {"text/x-tex", "text-x-generic", "file-typography"},
      {"text/x-patch", "text-x-generic", "file-diff"},
      {"text/calendar", "x-office-calendar", "file-time"},
      {"text/vcard", "text-x-generic", "file-description"},
      {"application/x-desktop", "text-x-generic", "file-settings"},
      {"application/pdf", "x-office-document", "file-type-pdf"},
      {"application/msword", "x-office-document", "file-type-doc"},
      {"application/vnd.openxmlformats-officedocument.wordprocessingml.document", "x-office-document",
       "file-type-docx"},
      {"application/vnd.oasis.opendocument.text", "x-office-document", "file-word"},
      {"application/vnd.ms-excel", "x-office-spreadsheet", "file-type-xls"},
      {"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "x-office-spreadsheet", "file-spreadsheet"},
      {"application/vnd.oasis.opendocument.spreadsheet", "x-office-spreadsheet", "file-spreadsheet"},
      {"application/vnd.oasis.opendocument.presentation", "x-office-presentation", "file-type-ppt"},
      {"application/vnd.ms-excel.sheet.macroEnabled.12", "application-x-generic", "file-type-xls"},
      {"application/vnd.ms-powerpoint", "x-office-presentation", "file-type-ppt"},
      {"application/epub+zip", "x-office-document", "book"},
      {"image/png", "image-x-generic", "file-type-png"},
      {"image/jpeg", "image-x-generic", "file-type-jpg"},
      {"image/svg+xml", "image-x-generic", "file-type-svg"},
      {"image/bmp", "image-x-generic", "file-type-bmp"},
      {"application/illustrator", "image-x-generic", "file-ai"},
      {"image/gif", "image-x-generic", "photo"},
      {"audio/mpeg", "audio-x-generic", "file-music"},
      {"video/mp4", "video-x-generic", "movie"},
      {"font/ttf", "font-x-generic", "file-typography"},
      {"application/x-font-snf", "application-x-generic", "file-typography"},
      {"application/zip", "package-x-generic", "file-type-zip"},
      {"application/x-tar", "package-x-generic", "file-zip"},
      {"application/x-compressed-tar", "package-x-generic", "file-zip"},
      {"application/vnd.efi.iso", "media-optical", "file-zip"},
      {"application/vnd.sqlite3", "application-x-generic", "file-database"},
      {"application/vnd.dbf", "x-office-document", "file-database"},
      {"application/pkix-cert", "application-x-generic", "file-certificate"},
      {"application/x-pkcs12", "application-x-generic", "file-certificate"},
      {"model/gltf-binary", "image-x-generic", "file-3d"},
      {"model/iges", "x-office-document", "file-3d"},
      {"application/vnd.debian.binary-package", "package-x-generic", "package"},
      {"application/xhtml+xml", "text-html", "file-type-html"},
      {"application/x-fishscript", "text-x-script", "file-code"},
      {"application/x-ipynb+json", "x-office-document", "file-word"},
      {"text/x-twig", "text-x-generic-template", "file-text"},
      {"application/octet-stream", "application-x-generic", "file-unknown"},
      {"application/x-unknown", "x-office-drawing", "file-ai"},
      {"application/x-unknown", "x-office-address-book", "file-description"},
      {"application/x-unknown", "application-x-executable", "file-code"},
      {"application/x-unknown", "model-x-generic", "file-3d"},
      {"application/vnd.ms-excel.sheet.macroEnabled.12", "x-office-spreadsheet", "file-type-xls"},
      {"image/png", "text-x-generic", "file-type-png"},
      {"text/x-unknown", "application-x-generic", "file-text"},
      {"image/x-unknown", "", "photo"},
      {"video/x-unknown", "", "movie"},
      {"audio/x-unknown", "", "file-music"},
      {"font/x-unknown", "", "file-typography"},
      {"application/x-unknown", "", "file-unknown"},
      {"", "", "file-unknown"},
  };
} // namespace

int main() {
  for (const auto& testCase : kCases) {
    const auto glyph = luciole::contentTypeGlyph(testCase.contentType, testCase.genericIconName);
    TEST_CHECK(glyph == testCase.glyph);
    TEST_CHECK(GlyphRegistry::contains(glyph));
  }
  TEST_CHECK(luciole::genericIconGlyph("text-x-script") == "file-code");
  TEST_CHECK(luciole::genericIconGlyph("application-x-generic").empty());
  std::println("Content type glyph mapping passed");
}
