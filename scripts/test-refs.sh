#!/bin/sh
# Tests scripts/check-refs.sh with a local repository in the place of GitHub.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unset GITHUB_ACTIONS GITHUB_WORKFLOW GITHUB_REF_TYPE GITHUB_EVENT_NAME GITHUB_REF
export GIT_CONFIG_GLOBAL="$work/config" GIT_CONFIG_NOSYSTEM=1
git config --global user.name Test
git config --global user.email test@example.org
git config --global init.defaultBranch main
git config --global uploadpack.allowFilter true
# As GitHub, the server gives out each commit that it has.
git config --global uploadpack.allowAnySHA1InWant true
git config --global "url.file://$work/remote/.insteadOf" https://github.com/courier-protocol/

remote="$work/remote/courier"
git init -q "$remote"
commit() { git -C "$remote" commit -q --allow-empty -m "$1" && git -C "$remote" rev-parse HEAD; }
released=$(commit released)
git -C "$remote" tag -a v0.1.0 -m v0.1.0
on_main=$(commit "on main")
commit newer >/dev/null
git -C "$remote" checkout -q -b topic
on_branch=$(commit "on a branch")
git -C "$remote" checkout -q main
# A commit that no branch has, as one of a fork.
git -C "$remote" checkout -q --detach
of_fork=$(commit "of a fork")
git -C "$remote" checkout -q main

project="$work/project"
mkdir -p "$project/scripts"
cp "$here/check-refs.sh" "$project/scripts/"
git init -q "$project"
git -C "$project" commit -q --allow-empty -m project
failed=0
check() { # expected(0|1) description revision option [environment...]
    expected=$1 text=$2 revision=$3 option=$4
    shift 4
    printf 'manifest:\n  projects:\n    - name: courier\n      url: https://github.com/courier-protocol/courier\n      revision: %s\n' \
        "$revision" >"$project/west.yml"
    result=0
    # shellcheck disable=SC2086 # no option is no argument
    env "$@" "$project/scripts/check-refs.sh" $option >"$work/out" 2>&1 || result=1
    if [ "$result" = "$expected" ]; then
        echo "ok   $text"
    else
        echo "FAIL $text"
        cat "$work/out"
        failed=1
    fi
}
main="GITHUB_ACTIONS=true GITHUB_WORKFLOW=ci GITHUB_REF_TYPE=branch GITHUB_EVENT_NAME=push GITHUB_REF=refs/heads/main"
environment() {
    case $1 in
    main) echo "$main" ;;
    pull) echo "$main GITHUB_EVENT_NAME=pull_request GITHUB_REF=refs/pull/7/merge" ;;
    tag) echo "$main GITHUB_WORKFLOW=release GITHUB_REF_TYPE=tag GITHUB_REF=refs/tags/v0.2.0" ;;
    manual) echo "$main GITHUB_WORKFLOW=release GITHUB_EVENT_NAME=workflow_dispatch" ;;
    esac
}
short=$(echo "$on_main" | cut -c1-10)
# shellcheck disable=SC2086 # the variables are lists
{
    for where in main pull; do
        e=$(environment "$where")
        check 0 "$where: commit in main" "$on_main" --auto $e
        check 0 "$where: released tag" "$released # v0.1.0" --auto $e
        check 1 "$where: tag of another commit" "$on_main # v0.1.0" --auto $e
        check 1 "$where: name of a branch" main --auto $e
        check 1 "$where: short hash" "$short" --auto $e
        check 1 "$where: commit of another branch" "$on_branch" --auto $e
        check 1 "$where: commit of a fork" "$of_fork" --auto $e
        check 1 "$where: unknown commit" 0123456789012345678901234567890123456789 --auto $e
    done
    for where in tag manual; do
        e=$(environment "$where")
        check 1 "release ($where): commit in main" "$on_main" --auto $e
        check 0 "release ($where): released tag" "$released # v0.1.0" --auto $e
    done
    check 1 "GitHub without more information: commit in main" "$on_main" --auto GITHUB_ACTIONS=true
    check 1 "called by another workflow: commit in main" "$on_main" --auto $main GITHUB_WORKFLOW=release
    check 1 "push to another branch: commit in main" "$on_main" --auto $main GITHUB_REF=refs/heads/x
    check 0 "local: commit in main" "$on_main" --auto A=b
    check 1 "without an option: commit in main" "$on_main" "" $main
    check 1 "--strict: commit in main" "$on_main" --strict $main
    git -C "$project" tag v0.2.0
    check 1 "local at a version tag: commit in main" "$on_main" --auto A=b
    rm -rf "$project/.git"
    check 1 "local without Git: commit in main" "$on_main" --auto A=b
}
exit $failed
