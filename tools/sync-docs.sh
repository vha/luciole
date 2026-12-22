#!/usr/bin/env bash
# Sync docs/user/*.md (flat, no subdirectories) into ../noctalia-docs/src/content/docs/luciole/ as .mdx.
# Existing .mdx files keep their hand-written frontmatter (title, description); only the body is refreshed. New files
# get a title from their first H1, and a leading H1 is dropped from the body. Stale .mdx files without a source are
# removed after a successful sync. GitHub callouts (> [!NOTE], > [!TIP], > [!WARNING]) become Starlight asides, and
# docs/user/assets/ is copied to src/assets/luciole/.
# Source docs use relative .md links so they render on GitHub; the site serves pages at /luciole/<name>/, so sibling
# links are rewritten here. Links to repository files (../../X) point at GitHub instead. Any relative .md link that
# survives the rewrite is reported, since it would 404.
# After syncing, rebuild the site (npm run build) before previewing: astro preview serves the prebuilt dist/.
# Usage: tools/sync-docs.sh [docs-site-root]
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
site_root="${1:-"$repo_root/../noctalia-docs"}"
dest_dir="$site_root/src/content/docs/luciole"
blob_url="https://github.com/noctalia-dev/luciole/blob/main"

mkdir -p "$dest_dir"

link_exprs=()
declare -A expected_mdx=()
for md in "$repo_root"/docs/user/*.md; do
    [[ -e "$md" ]] || continue
    base="$(basename "$md" .md)"
    expected_mdx["$dest_dir/$base.mdx"]=1
    link_exprs+=(-e "s|]($base.md)|](/luciole/$base/)|g")
    link_exprs+=(-e "s|]($base.md#|](/luciole/$base/#|g")
done
link_exprs+=(-e "s|](\.\./\.\./|]($blob_url/|g")
link_exprs+=(-e "s|](assets/|](../../../assets/luciole/|g")

for md in "$repo_root"/docs/user/*.md; do
    [[ -e "$md" ]] || continue
    base="$(basename "$md" .md)"
    mdx="$dest_dir/$base.mdx"

    h1="$(awk '/^# / { sub(/^# /, ""); print; exit }' "$md")"

    frontmatter=""
    if [[ -f "$mdx" ]]; then
        frontmatter="$(awk 'NR == 1 && $0 == "---" { fm = 1; print; next } fm && $0 == "---" { print; exit } fm { print }' "$mdx")"
    fi

    title=""
    if [[ -n "$frontmatter" ]]; then
        title="$(printf '%s\n' "$frontmatter" | awk '/^title: / { sub(/^title: /, ""); print; exit }')"
    fi
    if [[ -z "$title" ]]; then
        title="$h1"
        frontmatter="---
title: $title
---"
    fi
    if [[ -z "$title" ]]; then
        printf 'sync-docs: no title in %s, skipping\n' "$md" >&2
        continue
    fi

    {
        printf '%s\n' "$frontmatter"
        printf '\n'
        awk '
            NR == 1 && $0 == "---" { fm = 1; next }
            fm == 1 && $0 == "---" { fm = 0; next }
            fm == 1 { next }
            seen == 0 && /^# / { seen = 1; dropped = 1; next }
            dropped == 1 && /^$/ { dropped = 0; seen = 1; next }
            { seen = 1; print }
        ' "$md" | awk '
            /^> \[!NOTE\]$/ { print ":::note"; box = 1; next }
            /^> \[!TIP\]$/ { print ":::tip"; box = 1; next }
            /^> \[!WARNING\]$/ { print ":::caution"; box = 1; next }
            box && /^>/ { sub(/^> ?/, ""); print; next }
            box { print ":::"; box = 0 }
            { print }
            END { if (box) print ":::" }
        ' | sed "${link_exprs[@]}"
    } > "$mdx.tmp"

    leftover="$(grep -Eo '\]\([^)]*\.md[^)]*\)' "$mdx.tmp" | grep -Ev '\]\(https?://' || true)"
    if [[ -n "$leftover" ]]; then
        printf 'sync-docs: warning: %s has unsynced .md links:\n' "$base.md" >&2
        sed 's/^/  /' <<<"$leftover" >&2
    fi

    mv "$mdx.tmp" "$mdx"
    printf 'synced %s -> %s\n' "$base.md" "${mdx#"$site_root"/}"
done

for mdx in "$dest_dir"/*.mdx; do
    [[ -e "$mdx" ]] || continue
    if [[ -n "${expected_mdx["$mdx"]+present}" ]]; then
        continue
    fi
    rm "$mdx"
    printf 'removed stale %s\n' "${mdx#"$site_root"/}"
done

# Images referenced as ](assets/NAME) live in docs/user/assets/ and are copied to the site's src/assets/luciole/.
asset_source="$repo_root/docs/user/assets"
asset_dest="$site_root/src/assets/luciole"
if [[ -d "$asset_source" ]]; then
    mkdir -p "$asset_dest"
    cp -f "$asset_source"/* "$asset_dest"/
    for asset in "$asset_dest"/*; do
        [[ -e "$asset" ]] || continue
        if [[ ! -e "$asset_source/$(basename "$asset")" ]]; then
            rm "$asset"
            printf 'removed stale %s\n' "${asset#"$site_root"/}"
        fi
    done
fi
