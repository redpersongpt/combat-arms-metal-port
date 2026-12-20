#!/bin/sh
# mk/glog.sh [grep args...] - grep all game compile logs (build/obj/game/**/*.log)
find build/obj/game -name '*.log' -print0 | xargs -0 /usr/bin/grep -h "$@"
