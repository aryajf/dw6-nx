#!/usr/bin/bash
# Publish output/switch/dw6-nx/dw6-nx.nro as a release of the private repository. usage: [REPLACE=1] tools/release.sh v1.1 [notes.md]
# REPLACE=1: the release exists already; its tag moves to the current commit and its NRO and notes are replaced.
# main has to be committed and pushed. The NRO goes up in a branch "nro" without history; .github/workflows/release.yml does the rest.
cd "$(dirname "$0")/.." || exit 1
T=$1; V=$(tr -d "\r\n" < VERSION); N=output/switch/dw6-nx/dw6-nx.nro; NOTES=${2:-tools/release_notes.md}
[ "${T#v}" = "$V" ] || [ "${T#v}.0" = "$V" ] || { echo "the tag $T does not fit VERSION $V"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "there are changes that are not committed"; exit 1; }
git fetch -q origin main && [ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "main is not pushed"; exit 1; }
[ "$N" -nt VERSION ] && grep -aq "$V" build/a64/dw6-nx.nacp || { echo "build the NRO for $V first"; exit 1; }
grep -aqE "gh[pousr]_[A-Za-z0-9]{20}|github_pat_[A-Za-z0-9]{10}" "$N" && { echo "there is a token in the NRO"; exit 1; }
export GIT_INDEX_FILE=$PWD/build/release.index; rm -f "$GIT_INDEX_FILE"   # a separate index: the working folder is not touched
add() { git update-index --add --cacheinfo 100644,"$(git hash-object -w --stdin)","$1"; }
add dw6-nx.nro < "$N"; (cd "$(dirname "$N")" && sha256sum dw6-nx.nro | sed 's/ \*/  /') | add dw6-nx.nro.sha256; echo "$T" | add TAG; add NOTES.md < "$NOTES"
C=$(git commit-tree "$(git write-tree)" -m "NRO for $T") || exit 1
unset GIT_INDEX_FILE; git push -q --force origin "$C:refs/heads/nro" && git tag ${REPLACE:+-f} "$T" && git push -q ${REPLACE:+--force} origin "refs/tags/$T" || exit 1
for i in $(seq 30); do sleep 5; git ls-remote --exit-code origin refs/heads/nro > /dev/null; [ $? = 2 ] && { echo "$T is released"; exit 0; }; done   # 2: no such branch
echo "the branch nro is still there after 150 s: see the Actions tab"; exit 1
