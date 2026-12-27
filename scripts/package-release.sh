#!/bin/sh
# Makes the files of a release:
#
#   scripts/package-release.sh <output directory>
#
#   <module>-<version>.tar.gz     all files of this commit
#   <module>-<version>.cdx.json   SBOM (CycloneDX): the parts that the module links into a firmware
#   SHA256SUMS, NOTES.md
#
# It loads the protocol core of west.yml into a temporary directory. Needs cargo-cyclonedx. The
# same file is in courier-zephyr and dovecave-zephyr-sdk.
set -eu
cd "$(dirname "$0")/.."
mkdir -p "${1:?output directory}"
out=$(cd "$1" && pwd)
version=$(scripts/release.sh version)
module=$(sed -n 's/^name: //p' zephyr/module.yml)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

git archive --prefix="$module-$version/" -o "$out/$module-$version.tar.gz" HEAD

core=$(awk '$1 == "url:" { u = $2 } $1 == "revision:" && u ~ /\/courier$/ { print $2 }' west.yml)
git init -q "$work/courier"
git -C "$work/courier" fetch -q --depth 1 https://github.com/courier-protocol/courier "$core"
git -C "$work/courier" checkout -q FETCH_HEAD
(cd "$work/courier" && cargo cyclonedx --quiet --manifest-path crates/courier-zephyr/Cargo.toml \
    --format json --spec-version 1.5 --no-build-deps --override-filename release-sbom \
    --target thumbv8m.main-none-eabihf --all-features)
python3 - "$work/courier" "$out/$module-$version.cdx.json" "$module" "$version" <<'P'
import json, re, sys
core, out, module, version = sys.argv[1:]
text = open(core + "/crates/courier-zephyr/release-sbom.json").read()
bom = json.loads(text.replace("file://" + core, "file:///courier"))
library = bom["metadata"]["component"]
library.pop("components", None)
library["name"] += " (Rust crate of courier)"
manifest = open("west.yml").read()
modules = [{"type": "library", "name": module, "version": version, "bom-ref": module,
            "licenses": [{"license": {"id": "Apache-2.0"}}]}]
# The other modules of the project in west.yml.
for url, commit, tag in re.findall(r"url: (\S+)\n\s+revision: (\w+) # (v\S+)", manifest):
    path = url.split("github.com/")[1]
    if path.endswith("/courier"):
        continue
    modules.append({"type": "library", "name": path.split("/")[1], "version": tag[1:],
                    "bom-ref": path, "purl": f"pkg:github/{path}@{commit}",
                    "licenses": [{"license": {"id": "Apache-2.0"}}]})
bom["metadata"]["component"] = modules[0]
bom["components"] = modules[1:] + [library] + bom["components"]
bom.setdefault("dependencies", []).append(
    {"ref": module, "dependsOn": [m["bom-ref"] for m in modules[1:]] + [library["bom-ref"]]})
json.dump(bom, open(out, "w"), indent=2)
P
(cd "$out" && sha256sum "$module"-* >SHA256SUMS)
scripts/release.sh notes "v$version" >"$out/NOTES.md"
cat "$out/SHA256SUMS"
