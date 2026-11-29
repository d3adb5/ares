#!/usr/bin/env bash
# usage: mcpp-flags-toolchain.sh <toolchain dir> <parent dir>: prints the path: toolchain it made
# Its gcc/g++ add $CFLAGS/$CXXFLAGS (and $LDFLAGS when linking) to every call: mcpp reads no compiler flags from the
# environment, so makepkg's -march, hardening and LTO would be lost. The directory is named after the flags, so a
# flag change changes the compile commands and Ninja rebuilds. An unchanged directory is left alone: mcpp stamps the
# driver's mtime, and a fresh one made it rebuild its build programs but skip the host's (exit 127, no build-program).
set -euo pipefail

src=$(realpath -- "$1")
key=$(printf '%s\n' "$src" "${CFLAGS:-}" "${CXXFLAGS:-}" "${LDFLAGS:-}" | sha256sum | cut -c1-12)
dst=$(realpath -m -- "$2/flags-$key")
new=$(mktemp -d "$dst.XXXXXX")
trap 'rm -rf -- "$new"' EXIT
mkdir -p "$new/bin"
for tool in "$src"/bin/*; do
    [[ ${tool##*/} == gcc || ${tool##*/} == g++ ]] || ln -sfnT "$tool" "$new/bin/${tool##*/}"
done

wrap() { # <driver> <compile flags>
    local flags link
    read -ra flags <<< "$2"
    read -ra link <<< "${LDFLAGS:-}"
    {
        printf '#!/usr/bin/env bash\n'
        printf 'flags=(%s)\n' "${flags[*]@Q}"
        printf 'link=(%s)\n' "${link[*]@Q}"
        printf 'for a; do case $a in -c|-E|-S) link=(); break ;; esac; done\n'
        printf 'exec %q "${flags[@]}" "${link[@]}" "$@"\n' "$src/bin/$1"
    } > "$new/bin/$1"
    chmod 755 "$new/bin/$1"
}
wrap gcc "${CFLAGS:-}"
wrap g++ "${CXXFLAGS:-}"
if ! diff -r --no-dereference -- "$new" "$dst" >/dev/null 2>&1; then
    rm -rf -- "$dst"
    mv -T -- "$new" "$dst"
fi
echo "path:$dst"
