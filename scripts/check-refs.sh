#!/bin/sh
# Checks the references to the other repositories of the project: west.yml and courier.ref. The
# same file is in each repository that has references.
#
#   scripts/check-refs.sh [--strict | --auto]
#
# Without an option the rule of a release applies: each reference is the commit hash of a released
# tag, and the tag is in a comment behind it.
# --strict: as above, and a newer version is an error, not a warning.
# --auto: a full commit hash without a tag is permitted if the commit is in the history of `main`
#   or of a release tag of that repository. This applies only on `main`, in a pull request, and
#   outside of GitHub at a commit without a version tag. In every other case, and if the script
#   cannot find out the case, the rule of a release applies.
#
# scripts/test-refs.sh tests this file.
set -eu
cd "$(dirname "$0")/.."

# True only if this is certainly not a release.
development() {
    if [ -n "${GITHUB_ACTIONS:-}" ]; then
        # In a called workflow GITHUB_WORKFLOW is the name of the caller, here `release`.
        [ "${GITHUB_WORKFLOW:-}" = ci ] && [ "${GITHUB_REF_TYPE:-}" = branch ] || return 1
        case "${GITHUB_EVENT_NAME:-} ${GITHUB_REF:-}" in
        "push refs/heads/main" | "pull_request refs/pull/"*) return 0 ;;
        esac
        return 1
    fi
    tags_here=$(git tag --points-at HEAD 2>/dev/null) || return 1
    ! echo "$tags_here" | grep -q '^v'
}

strict=false
rule=release
case "${1:-}" in
"") ;;
--strict) strict=true ;;
--auto) if development; then rule=main; fi ;;
*) echo "unknown option $1" >&2; exit 2 ;;
esac
echo "rule: $rule"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# The history decides, not the existence of the commit: GitHub also gives out commits of forks
# under the address of the original repository.
in_history() { # url commit
    rm -rf "$work/history"
    git init -q --bare "$work/history"
    git -C "$work/history" fetch -q --filter=tree:0 "$1" \
        '+refs/heads/main:refs/heads/main' '+refs/tags/v*:refs/tags/v*' || return 1
    git -C "$work/history" rev-list --all >"$work/commits" || return 1
    grep -qxF "$2" "$work/commits"
}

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
    if ! echo "$commit" | grep -qxE '[0-9a-f]{40}'; then
        echo "FAIL: $name $commit is not a full commit hash" >&2
        failed=1
    elif [ "$tag" = - ] && [ $rule = main ]; then
        if in_history "$url" "$commit"; then
            echo "OK $name $commit is in the history of main"
        else
            echo "FAIL: $name $commit is not in the history of main or of a release" >&2
            failed=1
        fi
    elif [ -z "$released" ]; then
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
