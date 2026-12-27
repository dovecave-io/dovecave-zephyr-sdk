#!/bin/sh
# Checks the references to the other repositories of the project: west.yml and courier.ref. Each
# one is the commit hash of a released tag, and the tag is in a comment behind it.
#
#   scripts/check-refs.sh [--strict]
#
# Error: no tag, or the tag is another commit. Warning: a newer version exists. With --strict this
# is an error too. The same file is in each repository that has references.
set -eu
cd "$(dirname "$0")/.."
strict=false
[ "${1:-}" != --strict ] || strict=true
failed=0
# Lines "<address> <commit> <tag>".
refs() {
    [ ! -f west.yml ] || awk '
        $1 == "url:" { url = $2 }
        $1 == "revision:" && url ~ /github.com\/(courier-protocol|dovecave-io)\// {
            print url, $2, ($3 == "#" ? $4 : "-")
        }' west.yml
    [ ! -f courier.ref ] || sed '/^#/d; s/ # / /' courier.ref
}
list=$(refs)
[ -n "$list" ] || { echo "FAIL: no references found" >&2; exit 1; }
while read -r url commit tag; do
    name=${url##*/}
    tags=$(git ls-remote --tags "$url" 'v*')
    # For an annotated tag the line with ^{} has the commit.
    released=$(echo "$tags" | awk -v t="refs/tags/$tag" '$2 == t || $2 == t "^{}" { c = $1 } END { print c }')
    newest=$(echo "$tags" | sed -n 's|.*refs/tags/\(v[0-9.]*\)$|\1|p' | sort -V | tail -1)
    if [ -z "$released" ]; then
        echo "FAIL: $name $commit has no released tag ($tag)" >&2
        failed=1
    elif [ "$released" != "$commit" ]; then
        echo "FAIL: $name $tag is the commit $released, not $commit" >&2
        failed=1
    elif [ "$newest" != "$tag" ]; then
        text="$name $tag is outdated, the newest version is $newest"
        if [ -n "${GITHUB_ACTIONS:-}" ]; then echo "::warning::$text"; else echo "OUTDATED: $text"; fi
        [ $strict = false ] || failed=1
    else
        echo "OK $name $tag $commit"
    fi
done <<T
$list
T
exit $failed
