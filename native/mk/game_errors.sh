#!/bin/sh
# mk/game_errors.sh [MODULE...] - summary of the game compile logs ($BUILD/obj/game/<Mod>/**/*.log,
# BUILD defaults to build):
# failing objects per module and the most frequent error messages.
cd "$(dirname "$0")/.." || exit 1
mods=${*:-ClientFx CSShared CShell ObjShared Object GUIControls DClient NMWrapper UiLib TinyXML CAHashLib}
for m in $mods; do
    d=${BUILD:-build}/obj/game/$m
    [ -d $d ] || continue
    bad=$(find $d -name '*.log' -exec grep -l ' error: ' {} + 2>/dev/null | wc -l | tr -d ' ')
    ok=$(find $d -name '*.o' | wc -l | tr -d ' ')
    echo "$m: $ok objects, $bad failing"
done
find $(for m in $mods; do echo ${BUILD:-build}/obj/game/$m; done) -name '*.log' -exec grep -h ' error: ' {} + 2>/dev/null |
    sed -E 's/^[^ ]+:[0-9]+:[0-9]+: //' | sort | uniq -c | sort -rn | head -${TOP:-40}
