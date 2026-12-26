#!/bin/sh
# Releases the version in warpdrive/version.h: tags this commit on GitLab and GitHub, and puts the downloads on GitHub's
# Releases page with that version's notes from CHANGELOG.md. The "release" job in .gitlab-ci.yml runs it.
# By hand, "sh tool/release.sh notes" shows what the release would say.
set -eu
cd "$(dirname "$0")/.."
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' warpdrive/version.h | tr -d '\r')
tag=v$version
notes=$(tr -d '\r' < CHANGELOG.md | awk -v v="$version" '/^## / { on = $2 == v && $3 ~ /^\(....-..-..\)$/; next } on' | sed '/./,$!d')
[ -n "$notes" ] || { echo "CHANGELOG.md has no notes under \"## $version (date)\""; exit 1; }
notes="$notes

Installed on Windows? Press U on the main menu to get this one."
[ "${1:-}" != notes ] || { echo "$notes"; exit; }

set -- build/Descent-Warpdrive-Setup.exe build/Descent-Warpdrive-Windows.zip build-mac/Descent-Warpdrive-Mac.dmg \
    build-linux/Descent-Warpdrive-Linux.tar.gz
for f; do [ -s "$f" ] || { echo "$f is missing"; exit 1; }; done
at() { git ls-remote "$1" "refs/tags/$tag" | cut -f1; }
for r in origin github; do
    was=$(at $r)
    [ -z "$was" ] || [ "$was" = "$CI_COMMIT_SHA" ] || # this commit's: an earlier try got that far
        { echo "$version is out already. The next one needs its number in warpdrive/version.h and CHANGELOG.md"; exit 1; }
done

if [ -z "$(at origin)" ]; then # a job can't push to GitLab, but it can make a release there, and that makes the tag
    said=$(curl -sS --fail-with-body -H "JOB-TOKEN: $CI_JOB_TOKEN" "$CI_API_V4_URL/projects/$CI_PROJECT_ID/releases" \
        --data-urlencode "tag_name=$tag" --data-urlencode "ref=$CI_COMMIT_SHA" \
        --data-urlencode "name=Descent Warpdrive $version" --data-urlencode "description=$notes") || { echo "GitLab says: $said"; exit 1; }
fi
[ "$(at origin)" = "$CI_COMMIT_SHA" ] || { echo "GitLab didn't make the tag"; exit 1; }
git push github "$CI_COMMIT_SHA:refs/tags/$tag"
echo "$notes" | gh release create "$tag" -R "$HERE" --verify-tag --title "Descent Warpdrive $version" --notes-file - "$@"
