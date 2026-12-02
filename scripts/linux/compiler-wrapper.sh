#!/usr/bin/env bash
set -euo pipefail

# Usage: CXX="/path/compiler-wrapper.sh /path/to/g++" (and likewise for CC).
# A user-space compiler can target the actual Kylin system headers/libraries.
compiler=$1
shift
"$compiler" --sysroot=/ "$@"

# Kylin's execution control may block freshly linked build tools before CMake
# can run them. Label only outputs produced by this invocation, on explicit opt-in.
if [[ ${SENTWIN_KYSEC_LABEL_OUTPUTS:-0} == 1 ]] && command -v kysec_set >/dev/null; then
    output=a.out
    next=0
    for argument in "$@"; do
        if [[ $next == 1 ]]; then output=$argument; next=0; continue; fi
        if [[ $argument == -o ]]; then next=1
        elif [[ $argument == -o* ]]; then output=${argument:2}; fi
    done
    if [[ -f $output ]]; then kysec_set -n exectl -v verified "$output"; fi
fi
