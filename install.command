#!/bin/bash
# Installs all the G33KY Dragon plugins for this user and clears the quarantine flag.
cd "$(dirname "$0")" || exit 1
AU="$HOME/Library/Audio/Plug-Ins/Components"
VST="$HOME/Library/Audio/Plug-Ins/VST3"
mkdir -p "$AU" "$VST"
for N in "Vicious Logic" "Drumpster Logic" "G33KY Logic" "G33KY Logic Synth" "Faded Logic"; do
  rm -rf "$AU/$N.component" "$VST/$N.vst3"
  cp -R "$N.component" "$AU/" || exit 1
  cp -R "$N.vst3" "$VST/" || exit 1
  xattr -dr com.apple.quarantine "$AU/$N.component" "$VST/$N.vst3" 2>/dev/null
done
killall -9 AudioComponentRegistrar 2>/dev/null
echo "Installed. Restart Logic."
