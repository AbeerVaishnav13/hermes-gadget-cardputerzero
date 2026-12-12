#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat >&2 <<'EOF'
Usage: build-rocky-apt-feed.sh NEW_DEST PACKAGE...

Build a signed flat APT feed for Rocky CPZ Staging hermes-gadget arm64 packages.

Required environment variables:
  GNUPGHOME          Existing GnuPG home directory containing the signing key
  ROCKY_APT_SIGNER   Full 40-character uppercase hex GPG fingerprint
EOF
}

die() {
  printf 'error: %s\n' "$*" >&2
  exit 1
}

if [[ $# -lt 2 ]]; then
  usage
  exit 2
fi

dest="$1"
shift

if [[ -z "$dest" ]]; then
  die "NEW_DEST must not be empty"
fi

while [[ "$dest" != "/" && "$dest" == */ ]]; do
  dest="${dest%/}"
done

if [[ -e "$dest" || -L "$dest" ]]; then
  die "destination already exists: $dest"
fi

if [[ -z "${GNUPGHOME:-}" ]]; then
  die "GNUPGHOME must be set by caller"
fi
if [[ ! -d "$GNUPGHOME" ]]; then
  die "GNUPGHOME does not exist or is not a directory: $GNUPGHOME"
fi

if [[ -z "${ROCKY_APT_SIGNER:-}" ]]; then
  die "ROCKY_APT_SIGNER must be set by caller"
fi
if [[ ! "$ROCKY_APT_SIGNER" =~ ^[0-9A-F]{40}$ ]]; then
  die "ROCKY_APT_SIGNER must be a 40-character uppercase hex fingerprint"
fi

for cmd in dpkg-deb dpkg-scanpackages apt-ftparchive gzip gpg mktemp cp mv rm; do
  command -v "$cmd" >/dev/null 2>&1 || die "required command not found: $cmd"
done

if ! gpg --homedir "$GNUPGHOME" --batch --with-colons --list-secret-keys "$ROCKY_APT_SIGNER" 2>/dev/null \
  | grep -Fxq "fpr:::::::::${ROCKY_APT_SIGNER}:"; then
  die "signing secret key not found in GNUPGHOME for fingerprint: $ROCKY_APT_SIGNER"
fi

dest_parent="$(dirname -- "$dest")"
dest_base="$(basename -- "$dest")"
mkdir -p -- "$dest_parent"
dest_parent="$(cd -- "$dest_parent" && pwd -P)"
dest="$dest_parent/$dest_base"

stage_dir=""
meta_dir=""

cleanup() {
  if [[ -n "$meta_dir" && -d "$meta_dir" ]]; then
    rm -rf -- "$meta_dir"
  fi
  if [[ -n "$stage_dir" && -d "$stage_dir" ]]; then
    rm -rf -- "$stage_dir"
  fi
}
trap cleanup EXIT

stage_dir="$(mktemp -d -- "${dest_parent}/.${dest_base}.stage.XXXXXX")"
meta_dir="$(mktemp -d -- "${dest_parent}/.${dest_base}.meta.XXXXXX")"
chmod 0755 -- "$stage_dir"
mkdir -p -- "$stage_dir/pool"
chmod 0755 -- "$stage_dir/pool"

version_re='^[0-9]+\.[0-9]+\.[0-9]+\+rocky[1-9][0-9]*$'
declare -A seen_versions=()

for pkg in "$@"; do
  if [[ ! -f "$pkg" || ! -r "$pkg" ]]; then
    die "package file is not a readable regular file: $pkg"
  fi

  pkg_name="$(dpkg-deb -f -- "$pkg" Package)"
  pkg_arch="$(dpkg-deb -f -- "$pkg" Architecture)"
  pkg_ver="$(dpkg-deb -f -- "$pkg" Version)"

  if [[ "$pkg_name" != "hermes-gadget" ]]; then
    die "invalid Package field '$pkg_name' in $pkg (expected 'hermes-gadget')"
  fi
  if [[ "$pkg_arch" != "arm64" ]]; then
    die "invalid Architecture field '$pkg_arch' in $pkg (expected 'arm64')"
  fi
  if [[ ! "$pkg_ver" =~ $version_re ]]; then
    die "invalid Version field '$pkg_ver' in $pkg (must match $version_re)"
  fi

  if [[ -n "${seen_versions[$pkg_ver]:-}" ]]; then
    die "duplicate package version '$pkg_ver' ($pkg conflicts with ${seen_versions[$pkg_ver]})"
  fi
  seen_versions["$pkg_ver"]="$pkg"

  canonical_name="${pkg_name}_${pkg_ver}_${pkg_arch}.deb"
  cp -- "$pkg" "$stage_dir/pool/$canonical_name"
  chmod 0644 -- "$stage_dir/pool/$canonical_name"
done

(
  cd -- "$stage_dir"
  dpkg-scanpackages --multiversion pool /dev/null > "$meta_dir/Packages"
)
gzip -n -c -- "$meta_dir/Packages" > "$meta_dir/Packages.gz"
chmod 0644 -- "$meta_dir/Packages" "$meta_dir/Packages.gz"
mv -- "$meta_dir/Packages" "$stage_dir/Packages"
mv -- "$meta_dir/Packages.gz" "$stage_dir/Packages.gz"

apt-ftparchive \
  -o 'APT::FTPArchive::Release::Origin=Rocky CPZ Staging' \
  -o 'APT::FTPArchive::Release::Label=Rocky CPZ Staging' \
  -o 'APT::FTPArchive::Release::Architectures=arm64' \
  release "$stage_dir" > "$meta_dir/Release"

gpg \
  --homedir "$GNUPGHOME" \
  --batch \
  --yes \
  --no-tty \
  --digest-algo SHA256 \
  --local-user "$ROCKY_APT_SIGNER" \
  --clearsign \
  --output "$meta_dir/InRelease" \
  "$meta_dir/Release"

chmod 0644 -- "$meta_dir/Release" "$meta_dir/InRelease"
mv -- "$meta_dir/Release" "$stage_dir/Release"
mv -- "$meta_dir/InRelease" "$stage_dir/InRelease"

if [[ -e "$dest" || -L "$dest" ]]; then
  die "destination already exists: $dest"
fi

mv -T -- "$stage_dir" "$dest"
stage_dir=""
