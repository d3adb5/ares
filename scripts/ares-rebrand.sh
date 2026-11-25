#!/usr/bin/env bash
# Turn upstream Hermes naming into Ares naming, deterministically and idempotently.
#
#   scripts/ares-rebrand.sh           rewrite tracked text files, git mv renamed paths
#   scripts/ares-rebrand.sh --check   change nothing; fail if a rewrite or rename is due,
#                                     or a preprocessor guard names an undefined macro
#   scripts/ares-rebrand.sh [--check] PATH...   only these paths
#
# Kept on purpose (notes/upstream-sync.md): wire names (server_name, Hestia capability names, base "Apollo"),
# Hermes-KMS and everything of it, the announcement feed, ~/.config/hermes as the seed source, Sunshine's
# environment and protocol names (SUNSHINE_CLIENT_*, SUNSHINE_APP_*, SUNSHINE_SERVER_*), historic documents.
# In a file, a line containing "ares-rebrand: keep" is left alone, as is the line after "ares-rebrand: keep-next"
# and everything between "ares-rebrand: keep-begin" and "ares-rebrand: keep-end".
set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

check=0
if [[ ${1:-} == --check ]]; then
  check=1
  shift
fi

# Paths never rewritten nor renamed (git pathspecs).
excluded=(
  ':!third-party' ':!node_modules' ':!notes' ':!dist' ':!.github' ':!packaging/container'
  ':!CHANGELOG.md' ':!docs/changelog.md' ':!HERMES-PRODUCT-ROADMAP.md' ':!docs/announcements.md' ':!docs/feed'
  ':!docs/october-*' ':!docs/libvirtualhid-merge-handoff.md' ':!docs/branding.md' ':!docs/legal.md'
  ':!scripts/install.sh' ':!scripts/tests/installer-*' ':!scripts/publish-feed.sh' ':!scripts/ares-rebrand.sh'
  ':!ares.install' ':!tests/unit/test_config_migration.cpp' ':!tools/latency' ':!README.md'
  ':!capabilities.schema.json' ':!src_assets/common/assets/web/feed.*'   # wire schema, announcement feed
  # Hermes-KMS capture: its hermes_* names are the driver's.
  ':!src/platform/linux/kmsgrab.cpp' ':!src/platform/linux/hermes_kms_*' ':!tests/unit/platform/test_hermes_*'
)
# Hermes-KMS files above still get the macro renames.
macro_only=(
  'src/platform/linux/kmsgrab.cpp' 'src/platform/linux/hermes_kms_capture.h' 'src/platform/linux/hermes_kms_color.h'
  'tests/unit/platform/test_hermes_color.cpp' 'tests/unit/platform/test_hermes_cursor.cpp'
  'tests/unit/platform/test_hermes_hdr_gpu.cpp' 'tests/unit/platform/test_hermes_scanout.cpp'
)

if (($#)); then
  mapfile -t files < <(git ls-files -- "$@" "${excluded[@]}")
  mapfile -t macro_files < <(git ls-files -- "$@" | grep -Fx -f <(printf '%s\n' "${macro_only[@]}") || true)
else
  mapfile -t files < <(git ls-files -- . "${excluded[@]}")
  mapfile -t macro_files < <(git ls-files -- "${macro_only[@]}")
fi

export ARES_REBRAND_CHECK=$check
status=0

# Text rewrite. Prints "path" for each file it changed (or would change).
rewrite() {
  local mode=$1
  shift
  (($#)) || return 0
  ARES_REBRAND_MODE=$mode perl -e '
    use strict; use warnings;
    my $check = $ENV{ARES_REBRAND_CHECK};
    my $macro_only = $ENV{ARES_REBRAND_MODE} eq "macro";
    my @protect = (
      qr/(?i:hermes)[-_ ]?(?i:kms)[\w-]*/,              # Hermes-KMS and everything of it
      qr/\bhermes\.service\b/,                            # Hermes beside Ares
      qr/"HERMES_"|\bHERMES_(?:APP|CLIENT)_\w*/,          # aliases for scripts written for Hermes
      qr/\bSUNSHINE_(?:CLIENT|APP|SERVER)_\w*|\bSUNSHINE_MIGRATE_CONFIG\b/,  # Sunshine env and protocol
      qr{raw\.githubusercontent\.com/MrOz59/Hermes[\w/.-]*},                 # announcement feed
      qr{github\.com/MrOz59/Hermes/(?:issues|pull|commit|releases)\b[\w/#.-]*}, # upstream history
      qr/\bHermes#\d+/,                                  # upstream issue numbers
      qr/Hermes maintainers/,                             # the announcement feed authors
      qr/hermes-prelogin: generated/,                     # marks units older builds generated
      qr/\bHERMES-\d+\b/,                                # Hermes-KMS connector names
      qr/\bHermes(?:Color|CursorComposition|Scanout|HdrCuda|HdrGpu)\w*/, # Hermes-KMS test suites
      qr/\b(?:hermes-streaming|hermes-sunshine|gamescope-hermes-git)\b/,  # packages of other projects
    );
    sub convert {
      my ($s) = @_;
      $s =~ s/hermes-kms-card-broker/ares-kms-card-broker/g;
      $s =~ s/\bhermes_kms_(isolated_sessions|session_compositor)\b/$1/g;
      my @kept;
      for my $re (@protect) {
        $s =~ s/($re)/push @kept, $1; "\x00" . $#kept . "\x00"/ge;
      }
      $s =~ s/\bSUNSHINE_(?=[A-Z0-9])/ARES_/g;
      unless ($macro_only) {
        $s =~ s/io\.github\.mroz59\.Hermes/io.github.d3adb5.Ares/g;
        $s =~ s{github\.com/MrOz59/Hermes/(blob|tree)/main\b}{github.com/d3adb5/ares/$1/master}g;
        $s =~ s{github\.com/MrOz59/Hermes\b}{github.com/d3adb5/ares}g;
        $s =~ s/\bcd Hermes\b/cd ares/g;
        $s =~ s/\b([Aa]) Hermes\b/$1n Ares/g;
        $s =~ s/HERMES/ARES/g;
        $s =~ s/Hermes/Ares/g;
        $s =~ s/hermes/ares/g;
      }
      $s =~ s/\x00(\d+)\x00/$kept[$1]/g;
      return $s;
    }
    for my $file (@ARGV) {
      open(my $in, "<", $file) or next;
      local $/; my $text = <$in> // ""; close $in;
      next if $text =~ /\x00/;                            # binary
      my ($out, $keep, $next) = ("", 0, 0);
      for my $line (split /(?<=\n)/, $text) {
        if ($line =~ /ares-rebrand: keep-begin/) { $keep = 1; }
        if ($keep || $next || $line =~ /ares-rebrand: keep(?!-)/) { $out .= $line; }
        else { $out .= convert($line); }
        $next = $line =~ /ares-rebrand: keep-next/ ? 1 : 0;
        if ($line =~ /ares-rebrand: keep-end/) { $keep = 0; }
      }
      next if $out eq $text;
      print "$file\n";
      unless ($check) { open(my $o, ">", $file) or die "$file: $!"; print $o $out; close $o; }
    }
  ' "$@"
}

changed=$(rewrite full "${files[@]}"; rewrite macro "${macro_files[@]}")
if [[ -n $changed ]]; then
  if ((check)); then
    echo "rebrand due in:" >&2
    sed 's/^/  /' <<<"$changed" >&2
    status=1
  else
    echo "rewrote:"; sed 's/^/  /' <<<"$changed"
  fi
fi

# Path renames, with the same rules as the text.
for path in "${files[@]}"; do
  new=$(printf '%s' "$path" | perl -pe '
    s/io\.github\.mroz59\.Hermes/io.github.d3adb5.Ares/g;
    next if /(?i:hermes)[-_ ]?(?i:kms)/ && !/hermes-kms-card-broker/;
    s/hermes-kms-card-broker/ares-kms-card-broker/g; s/HERMES/ARES/g; s/Hermes/Ares/g; s/hermes/ares/g;')
  [[ $new == "$path" ]] && continue
  if ((check)); then
    echo "rename due: $path -> $new" >&2
    status=1
  else
    mkdir -p "$(dirname "$new")"
    git mv -f -- "$path" "$new"
    echo "renamed: $path -> $new"
  fi
done

# Preprocessor guards must name macros the build defines: a stale name compiles, silently without its code.
if ((check)); then
  mapfile -t sources < <(git ls-files -- 'src/*' 'tests/*' 'tools/*' ':!tools/latency' | grep -E '\.(c|cc|cpp|cppm|h|hpp|mm)$')
  stale=$(grep -nHE '^\s*#\s*(if|ifdef|ifndef|elif)\b.*\b(SUNSHINE|HERMES)_[A-Z0-9_]+' -- "${sources[@]}" |
    grep -vE '\bHERMES_KMS' || true)
  if [[ -n $stale ]]; then
    echo "preprocessor guards with upstream names:" >&2
    sed 's/^/  /' <<<"$stale" >&2
    status=1
  fi
  guards=$(grep -ohE '^\s*#\s*(if|ifdef|ifndef|elif)\b.*' -- "${sources[@]}" | grep -oE '\bARES_[A-Z0-9_]+' | sort -u)
  defined=$({
    grep -ohE '#\s*define\s+ARES_[A-Z0-9_]+' -- "${sources[@]}" | grep -oE 'ARES_[A-Z0-9_]+'
    git ls-files -z -- 'CMakeLists.txt' '*.cmake' '*/CMakeLists.txt' 'mcpp.toml' '*/mcpp.toml' '*/build.mcpp' '.github/workflows/*' \
      ':!third-party' | xargs -0r grep -ohE 'ARES_[A-Z0-9_]+' || true
  } | sort -u)
  undefined=$(comm -23 <(printf '%s\n' "$guards") <(printf '%s\n' "$defined") | grep . || true)
  if [[ -n $undefined ]]; then
    echo "preprocessor guards on macros the build never defines:" >&2
    sed 's/^/  /' <<<"$undefined" >&2
    status=1
  fi
fi

exit $status
