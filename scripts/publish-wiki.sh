#!/usr/bin/env bash
# Copies docs/wiki to the GitHub wiki, which is a git repository of its own.
# In docs/wiki the links are written so that they work when you read the pages in the repository
# ("Joints.md", "images/x.png"). The wiki wants "Joints", and full addresses for pictures, so that is changed here.
# Pages made by hand in the wiki are left alone, but one with the same name as a page here is replaced.
# Usage: scripts/publish-wiki.sh <wiki git address> <address the pictures are served from>
set -euo pipefail
wiki="$1"
pictures="${2%/}"
here="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "${work:?}"' EXIT

if ! git clone --quiet --depth 1 "$wiki" "$work/wiki"; then
  echo "The wiki doesn't exist yet. Open the Wiki tab on GitHub, press 'Create the first page' and save it." >&2
  echo "Then run this again. What you write on that page doesn't matter: it is replaced." >&2
  exit 1
fi

cp -r "$here/docs/wiki/." "$work/wiki/"
for page in "$here"/docs/wiki/*.md; do
  sed -E -i \
    -e 's#\]\(([A-Za-z0-9_-]+)\.md(\#[^)]*)?\)#](\1\2)#g' \
    -e "s#\]\((images|icons)/#](${pictures}/\1/#g" \
    -e "s#src=\"(images|icons)/#src=\"${pictures}/\1/#g" \
    "$work/wiki/$(basename "$page")"
done

cd "$work/wiki"
git add -A
if git diff --cached --quiet; then
  echo "The wiki is up to date."
  exit 0
fi
git -c user.name="github-actions[bot]" -c user.email="41898282+github-actions[bot]@users.noreply.github.com" \
  commit --quiet -m "Update from docs/wiki"
git push --quiet origin HEAD
echo "The wiki is updated."
