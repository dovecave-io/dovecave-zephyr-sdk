#!/bin/sh
# Helper of a release. RELEASING.md has the procedure.
#
#   scripts/release.sh version         prints the version of the files
#   scripts/release.sh check <tag>     compares the tag with the version, CHANGELOG.md, the branch
#                                      main and the references to other repositories
#   scripts/release.sh notes <tag>     prints the text of the release
#   scripts/release.sh verify <tag>    loads the release into build/release/<tag>, and checks the
#                                      sums and the attestation of each file. Needs gh
#
# The same file is in each repository of the project.
set -eu
cd "$(dirname "$0")/.."
fail() {
    echo "FAIL: $*" >&2
    exit 1
}
version() {
    if [ -f VERSION ]; then
        cat VERSION
    else
        sed -n '/^\[workspace.package\]/,/^\[/s/^version = "\(.*\)"$/\1/p' Cargo.toml
    fi
}
# The part of CHANGELOG.md between the heading of the version and the next one.
changes() { awk -v v="$1" '/^## / { on = ($2 == v); next } on' CHANGELOG.md; }
repository() { git remote get-url "$(git remote | head -1)" | sed 's|.*github.com[:/]||; s|\.git$||'; }

command=${1:?version, check, notes or verify}
[ "$command" = version ] || tag=${2:?tag, for example v0.1.0}
case $command in
version) version ;;
check)
    [ "$tag" = "v$(version)" ] || fail "the tag is $tag, the version of the files is $(version)"
    [ -n "$(changes "${tag#v}")" ] || fail "CHANGELOG.md has no section ${tag#v}"
    main=$(git for-each-ref --format='%(refname)' 'refs/remotes/*/main' | head -1)
    git merge-base --is-ancestor HEAD "$main" || fail "the commit is not on the branch main"
    [ ! -x scripts/check-refs.sh ] || scripts/check-refs.sh
    echo "PASS $tag"
    ;;
notes)
    changes "${tag#v}"
    [ ! -f west.yml ] || cat <<T

## Use in a west manifest

\`\`\`yaml
    - name: $(basename "${GITHUB_REPOSITORY:-$(repository)}")
      url: https://github.com/${GITHUB_REPOSITORY:-$(repository)}
      revision: $(git rev-parse HEAD) # $tag
      import: true
\`\`\`
T
    cat <<T

## Verify the files

\`SHA256SUMS\` contains the sum of each file. GitHub attests that the workflow of
this repository built the files from this tag.

\`\`\`
sha256sum -c SHA256SUMS
gh attestation verify <file> --repo ${GITHUB_REPOSITORY:-$(repository)}
\`\`\`
T
    ;;
verify)
    repo=${GITHUB_REPOSITORY:-$(repository)}
    out=build/release/$tag
    rm -rf "$out"
    mkdir -p "$out"
    gh release download "$tag" --repo "$repo" --dir "$out"
    cd "$out"
    if command -v sha256sum >/dev/null; then sha256sum -c SHA256SUMS; else shasum -a 256 -c SHA256SUMS; fi
    for f in *; do
        [ "$f" = SHA256SUMS ] || grep -q " [ *]*$f\$" SHA256SUMS || fail "$f is not in SHA256SUMS"
        [ "$f" != SHA256SUMS ] || continue
        gh attestation verify "$f" --repo "$repo" --source-ref "refs/tags/$tag" \
            --signer-workflow "$repo/.github/workflows/release.yml" >/dev/null ||
            fail "no valid attestation for $f"
        echo "$f: attestation OK"
    done
    echo "PASS $out"
    ;;
*) fail "unknown command $command" ;;
esac
