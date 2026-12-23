#!/usr/bin/env bash
# Turn upstream Hermes naming into Ares naming, deterministically and idempotently.
#
#   scripts/ares-rebrand.sh             rewrite tracked text files, git mv renamed paths
#   scripts/ares-rebrand.sh --check     change nothing; fail if a rewrite or rename is due,
#                                       or a preprocessor guard names a macro the build never defines
#   scripts/ares-rebrand.sh [--check] PATH...   only these paths
#   scripts/ares-rebrand.sh --resolve FILE...   in conflicted (diff3) files, settle every hunk where the sides
#                                       differ only by the rebrand, or one side only rebranded the base
#                                       (run the rewrite after)
#
# Kept on purpose (notes/upstream-sync.md): wire names (server_name, Hestia capability names, base "Apollo"),
# Hermes-KMS and everything of it, the announcement feed, ~/.config/hermes as the seed source, Sunshine's
# environment and protocol names (SUNSHINE_CLIENT_*, SUNSHINE_APP_*, SUNSHINE_SERVER_*), historic documents.
# In a file, a line containing "ares-rebrand: keep" is left alone, as is the line after "ares-rebrand: keep-next"
# and everything between "ares-rebrand: keep-begin" and "ares-rebrand: keep-end".
set -euo pipefail

cd "$(git rev-parse --show-toplevel)"

mode=rewrite
case ${1:-} in
  --check) mode=check; shift ;;
  --resolve) mode=resolve; shift ;;
esac

# Paths never rewritten nor renamed (git pathspecs).
excluded=(
  ':!third-party' ':!node_modules' ':!notes' ':!dist' ':!packaging/container'
  ':!CHANGELOG.md' ':!docs/changelog.md' ':!HERMES-PRODUCT-ROADMAP.md' ':!docs/announcements.md' ':!docs/feed'
  ':!docs/october-*' ':!docs/libvirtualhid-merge-handoff.md' ':!docs/branding.md' ':!docs/legal.md'
  ':!scripts/install.sh' ':!scripts/tests/installer-*' ':!scripts/publish-feed.sh' ':!scripts/ares-rebrand.sh'
  ':!ares.install' ':!tests/unit/test_config_migration.cpp' ':!tools/latency' ':!README.md' ':!CLAUDE.md'
  ':!capabilities.schema.json'   # the wire's schema
  # Hermes-KMS capture: its hermes_* names are the driver's.
  ':!src/platform/linux/kmsgrab.cpp' ':!src/platform/linux/hermes_kms_*' ':!tests/unit/platform/test_hermes_*'
)
# Hermes-KMS files above still get the macro renames (Hermes-KMS names stay protected).
macro_only=(
  'src/platform/linux/kmsgrab.cpp' 'src/platform/linux/hermes_kms_capture.h' 'src/platform/linux/hermes_kms_color.h'
  'tests/unit/platform/test_hermes_color.cpp' 'tests/unit/platform/test_hermes_cursor.cpp'
  'tests/unit/platform/test_hermes_hdr_gpu.cpp' 'tests/unit/platform/test_hermes_scanout.cpp'
)

# The rules, shared by every mode: convert($line, $macro_only) and rebrand($text, $macro_only).
read -r -d '' rules <<'PERL' || true
use strict; use warnings;
my @protect = (
  qr/(?i:hermes)[-_ ]?(?i:kms)[\w-]*/,                    # Hermes-KMS and everything of it
  qr/"HERMES_"/,                                          # prefix of the aliases for scripts written for Hermes
  qr/\bSUNSHINE_(?:CLIENT|APP|SERVER)_\w*|\bSUNSHINE_MIGRATE_CONFIG\b/,     # Sunshine env and protocol
  qr{raw\.githubusercontent\.com/(?:MrOz59|Open-Pantheon)/Hermes[\w/.-]*},     # announcement feed
  qr{github\.com/(?:MrOz59|Open-Pantheon)/Hermes/(?:(?:issues|pull|commit)/[0-9a-f]|releases/)[\w/#.-]*}, # upstream history
  qr{\bOpen-Pantheon/hermescope\b},                     # Hermes' Gamescope, another project
  qr/\bHermes#\d+/,                                       # upstream issue numbers
  qr/Hermes maintainers/,                                 # the announcement feed authors
  qr/hermes-prelogin: generated/,                         # marks units older builds generated
  qr/\bHERMES-\d+\b/,                                     # Hermes-KMS connector names
  qr/\bHermes(?:Color|CursorComposition|Scanout|HdrCuda|HdrGpu)\w*/,       # Hermes-KMS test suites
  qr/\b(?:hermes-sunshine|gamescope-hermes-git)\b/,                         # packages of other projects
);
sub convert {
  my ($s, $macro_only) = @_;
  $s =~ s/hermes-kms-card-broker/ares-kms-card-broker/g;
  $s =~ s/\bhermes-streaming\b/ares/g;                              # upstream's Arch package name
  $s =~ s/\bhermes_kms_(isolated_sessions|session_compositor)(?=_desc\b|_warning\b|\b)/$1/g;  # and their locale keys
  my @kept;
  for my $re (@protect) {
    $s =~ s/($re)/push @kept, $1; "\x00" . $#kept . "\x00"/ge;
  }
  $s =~ s/(?:\b|(?<=-D))SUNSHINE_(?=[A-Z0-9])/ARES_/g;          # -D: compiler and CMake definitions
  $s =~ s/(?:\b|(?<=-D))HERMES_(?=[A-Z0-9])/ARES_/g if $macro_only;
  unless ($macro_only) {
    $s =~ s/io\.github\.mroz59\.Hermes/io.github.d3adb5.Ares/g;
    $s =~ s/\bio\.github\.mroz59\b/io.github.d3adb5/g;              # AppStream developer id
    # Hermes moved from MrOz59 to the Open-Pantheon organization on 2026-12-09.
    $s =~ s{github\.com/(?:MrOz59|Open-Pantheon)/Hermes/(blob|tree)/main\b}{github.com/d3adb5/ares/$1/master}g;
    $s =~ s{github\.com/(?:MrOz59|Open-Pantheon)/Hermes\b}{github.com/d3adb5/ares}g;
    $s =~ s{\b(?:MrOz59|Open-Pantheon)/Hermes\b}{d3adb5/ares}g;        # API URLs, owner/repo strings
    $s =~ s{\b(?:mroz59|open-pantheon)\.github\.io/Hermes\b}{d3adb5.github.io/ares}g;
    $s =~ s/\bcd Hermes\b/cd ares/g;
    # Articles before a vowel: English "an", Hungarian "az", Italian "ad"; other languages keep theirs.
    our $lang;
    if (!defined $lang || $lang eq 'en') { $s =~ s/\b([Aa]) Hermes\b/$1n Ares/g }
    elsif ($lang eq 'hu') { $s =~ s/\b([Aa]) Hermes/$1z Ares/g }
    elsif ($lang eq 'it') { $s =~ s/\b([Aa]) Hermes\b/$1d Ares/g }
    $s =~ s/HERMES/ARES/g;
    $s =~ s/Hermes/Ares/g;
    $s =~ s/hermes/ares/g;
  }
  $s =~ s/\x00(\d+)\x00/$kept[$1]/g;
  return $s;
}
sub rebrand {
  my ($text, $macro_only) = @_;
  my ($out, $keep, $next) = ("", 0, 0);
  for my $line (split /(?<=\n)/, $text) {
    $keep = 1 if $line =~ /ares-rebrand: keep-begin/;
    $out .= ($keep || $next || $line =~ /ares-rebrand: keep(?!-)/) ? $line : convert($line, $macro_only);
    $next = $line =~ /ares-rebrand: keep-next/ ? 1 : 0;
    $keep = 0 if $line =~ /ares-rebrand: keep-end/;
  }
  return $out;
}
sub slurp { my ($f) = @_; open(my $in, "<", $f) or return undef; local $/; my $t = <$in> // ""; close $in; $t }
sub spew { my ($f, $t) = @_; open(my $o, ">", $f) or die "$f: $!"; print $o $t; close $o }
PERL

if [[ $mode == resolve ]]; then
  # diff3 hunks: <<<<<<< ours ||||||| base ======= theirs >>>>>>>; plain merge hunks work too.
  perl -e "$rules"'
    # Upstream renamed Apollo leftovers to Hermes where Ares had renamed only the text: those are renames too.
    sub same {
      my @t = map { my $t = rebrand($_, 0); $t =~ s/APOLLO/ARES/g; $t =~ s/Apollo/Ares/g; $t =~ s/apollo/ares/g; $t } @_;
      return $t[0] eq $t[1];
    }
    my ($taken, $kept, $left) = (0, 0, 0);
    for my $file (@ARGV) {
      my $text = slurp($file) // next;
      $text =~ s{^<<<<<<<[^\n]*\n(.*?)(?:^\|\|\|\|\|\|\|[^\n]*\n(.*?))?^=======\n(.*?)^>>>>>>>[^\n]*\n}{
        my ($ours, $base, $theirs) = ($1, $2, $3);
        if (same($ours, $theirs)) { $taken++; $theirs }
        # A side that only rebranded the base made no change of its own: the other side wins.
        elsif (defined $base && same($ours, $base)) { $taken++; $theirs }
        elsif (defined $base && same($theirs, $base)) { $kept++; $ours }
        else { $left++; $& }
      }gmse;
      spew($file, $text);
    }
    print "took upstream in $taken hunks, Ares in $kept (the other side only renamed); $left need a hand\n";
  ' "$@"
  exit 0
fi

if (($#)); then
  mapfile -t files < <(git ls-files -- "$@" "${excluded[@]}")
  mapfile -t macro_files < <(git ls-files -- "$@" | grep -Fx -f <(printf '%s\n' "${macro_only[@]}") || true)
else
  mapfile -t files < <(git ls-files -- . "${excluded[@]}")
  mapfile -t macro_files < <(git ls-files -- "${macro_only[@]}")
fi

check=0
[[ $mode == check ]] && check=1
status=0

# Text rewrite. Prints each file it changed (or would change).
rewrite() {
  local macro=$1
  shift
  (($#)) || return 0
  ARES_REBRAND_CHECK=$check ARES_REBRAND_MACRO=$macro perl -e "$rules"'
    for my $file (@ARGV) {
      my $text = slurp($file) // next;
      next if $text =~ /\x00/;                                # binary
      our $lang = $file =~ m{/locale/([\w-]+)\.json$} ? $1 : "en";
      my $out = rebrand($text, $ENV{ARES_REBRAND_MACRO});
      next if $out eq $text;
      print "$file\n";
      spew($file, $out) unless $ENV{ARES_REBRAND_CHECK};
    }
  ' "$@"
}

changed=$(rewrite 0 "${files[@]}"; rewrite 1 "${macro_files[@]}")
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
  mapfile -t sources < <(git ls-files -- 'src/*' 'tests/*' 'tools/*' 'mcpp/*' ':!tools/latency' |
    grep -E '\.(c|cc|cpp|cppm|cu|h|hpp|mm)$')
  stale=$(grep -nHsE -d skip '^\s*#\s*(if|ifdef|ifndef|elif)\b.*\b(SUNSHINE|HERMES)_[A-Z0-9_]+' -- "${sources[@]}" |
    grep -vE '\bHERMES_KMS' || true)
  if [[ -n $stale ]]; then
    echo "preprocessor guards with upstream names:" >&2
    sed 's/^/  /' <<<"$stale" >&2
    status=1
  fi
  guards=$(grep -ohsE -d skip '^\s*#\s*(if|ifdef|ifndef|elif)\b.*' -- "${sources[@]}" | grep -oE '\bARES_[A-Z0-9_]+' | sort -u)
  defined=$({
    grep -ohsE -d skip '#\s*define\s+ARES_[A-Z0-9_]+' -- "${sources[@]}" | grep -oE 'ARES_[A-Z0-9_]+'
    # Build definitions: CMake, mcpp manifests and build scripts (defines = [...], mcpp::define, -D), CI.
    git ls-files -z -- 'CMakeLists.txt' '*.cmake' '*/CMakeLists.txt' 'mcpp.toml' 'mcpp/*' '*/mcpp.toml' \
      '.github/workflows/*' ':!third-party' | xargs -0r grep -ohsE -d skip 'ARES_[A-Z0-9_]+' || true
  } | sort -u)
  # Guards no build defines on purpose: the Flatpak build is gone (its branches are dead code).
  defined+=$'\nARES_BUILD_FLATPAK'
  defined=$(sort -u <<<"$defined")
  undefined=$(comm -23 <(printf '%s\n' "$guards") <(printf '%s\n' "$defined") | grep . || true)
  if [[ -n $undefined ]]; then
    echo "preprocessor guards on macros the build never defines:" >&2
    sed 's/^/  /' <<<"$undefined" >&2
    status=1
  fi
fi

exit $status
