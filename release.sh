#!/bin/sh
# Builds a release of Loudmix and prepares the files to upload to GitHub Releases.
#   UPDATE_REPO=yourname/loudmix ./release.sh
# Every release must contain Loudmix.exe AND Loudmix.exe.sha256 - the updater refuses
# to install anything whose SHA-256 fingerprint it can't check.
set -e
cd "$(dirname "$0")"
if [ -z "$UPDATE_REPO" ]; then echo "Set UPDATE_REPO=owner/repo first (your GitHub repository)."; exit 1; fi
VER=$(sed -n 's/.*#define APP_VERSION *"\(.*\)".*/\1/p' src/common.h)
UPDATE_REPO="$UPDATE_REPO" ./build.sh
(cd build && sha256sum Loudmix.exe > Loudmix.exe.sha256 && cat Loudmix.exe.sha256)
# Microsoft Defender scan - the release stops here if anything is found
MP="/c/Program Files/Windows Defender/MpCmdRun.exe"
if [ -x "$MP" ]; then
  if out=$("$MP" -Scan -ScanType 3 -File "$(cygpath -w "$PWD/build/Loudmix.exe")" -DisableRemediation); then
    echo "$out" | tail -1
  else
    echo "$out" | tail -3; echo "DEFENDER FOUND SOMETHING - release stopped"; exit 1
  fi
else
  echo "(Defender command line not found - scan skipped)"
fi
# refresh the README artwork (download button + badges show the version and size)
python tools/make_readme_art.py
echo
echo "Release v$VER is ready. Publish it with the GitHub CLI:"
echo "  gh release create v$VER build/Loudmix.exe build/Loudmix.exe.sha256 --repo $UPDATE_REPO --title \"Loudmix $VER\" --notes \"What changed...\""
echo "Then commit docs/ so the README shows v$VER."
echo "(or upload both files on github.com > your repo > Releases > Draft a new release, tag v$VER)"
