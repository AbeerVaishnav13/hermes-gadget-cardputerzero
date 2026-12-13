#!/usr/bin/env bash
# Runs inside the cross image (started by tools/build-arm64.sh, which mounts
# the project read-only at /work and only the build and output directories
# writable). Cross-builds for arm64 and assembles the store .deb.
#
#   container-build.sh app     the app: CMake project at the root, tests off,
#                              build tree build/arm64, package into out/
#   container-build.sh smoke   packaging/toolchain-smoke (toolchain + libraries)
#                              through the same pipeline into build/arm64-smoke/
#
# Why dpkg-deb and not CPack: the store judges the archive itself (paths,
# modes, owners, control fields), so the tree is assembled explicitly and
# packed with `dpkg-deb --root-owner-group`; Depends comes from
# dpkg-shlibdeps run in cross mode against the arm64 multiarch libraries; and
# the top-level CMakeLists.txt needs no packaging rules beyond its existing
# install(TARGETS ... DESTINATION bin).
set -euo pipefail
umask 022

mode=${1:?usage: container-build.sh app|smoke}
SRC=/work
PKG=hermes-gadget
TRIPLE=aarch64-linux-gnu
JOBS=${CZ_JOBS:-$(nproc)}

case "$mode" in
  app)   project=$SRC;                           build=$SRC/build/arm64;       outdir=$SRC/out ;;
  smoke) project=$SRC/packaging/toolchain-smoke; build=$SRC/build/arm64-smoke; outdir=$SRC/build/arm64-smoke ;;
  *) echo "unknown mode: $mode" >&2; exit 2 ;;
esac

# The package version defaults to the upstream project version (top-level CMakeLists.txt),
# and can be overridden for the .deb only via CZ_DEB_VERSION (e.g. "0.1.0+rocky1").
upstream_version=$(sed -n -E 's/^project\([^)]*VERSION[[:space:]]+([0-9][0-9A-Za-z.+~-]*).*/\1/p' "$SRC/CMakeLists.txt" | head -n1)
[[ -n "$upstream_version" ]] || { echo "no project VERSION in CMakeLists.txt" >&2; exit 1; }

version=$upstream_version
if [[ -n "${CZ_DEB_VERSION:-}" ]]; then
  version=$CZ_DEB_VERSION
  if [[ ! "$version" =~ ^[0-9][0-9A-Za-z.+~-]*$ ]]; then
    echo "invalid CZ_DEB_VERSION (must match ^[0-9][0-9A-Za-z.+~-]*$): $version" >&2
    exit 1
  fi
  if ! dpkg --validate-version -- "$version"; then
    echo "invalid CZ_DEB_VERSION (dpkg --validate-version failed): $version" >&2
    exit 1
  fi
fi

# A failed build must not leave an older package behind under the same name.
rm -f "$outdir/${PKG}_${version}_arm64.deb"

echo "==> configure ($mode, $PKG $version)"
cmake -S "$project" -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchains/$TRIPLE.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCZ_BUILD_TESTS=OFF \
  ${CZ_CMAKE_ARGS:-}

if [[ "$mode" == app ]]; then
  cached=$(sed -n 's/^CMAKE_PROJECT_VERSION:[A-Z]*=//p' "$build/CMakeCache.txt")
  [[ "$cached" == "$upstream_version" ]] || { echo "version mismatch: CMakeLists.txt $upstream_version, cache $cached" >&2; exit 1; }
fi

echo "==> build (-j$JOBS)"
cmake --build "$build" -j "$JOBS"

# The tree is staged where dpkg-shlibdeps expects a package directory.
work=$build/pkgwork
stage=$work/debian/$PKG
rm -rf "$work"
mkdir -p "$stage"
echo "==> install (stripped) into $stage"
DESTDIR="$stage" cmake --install "$build" --strip

# Only the binary (and data a layer installs under its own package
# directory) may come from install(); anything else, such as a static library
# or headers, would be rejected by the store's path policy.
unexpected=$(cd "$stage" && find . -mindepth 1 ! -type d -printf '%P\n' |
  grep -v -E "^usr/bin/$PKG\$|^usr/(share|lib)/$PKG/|^usr/lib/systemd/system/rocky-apt-check(\.socket|@\.service)\$" || true)
if [[ -n "$unexpected" ]]; then
  echo "install() put files outside the package layout:" >&2
  echo "$unexpected" | sed 's/^/  /' >&2
  exit 1
fi
bin=$stage/usr/bin/$PKG
[[ -n "$(find "$bin" -maxdepth 0 -type f -perm -111 -print)" ]] || { echo "missing $bin after install" >&2; exit 1; }
file "$bin"

echo "==> package files"
install -D -m 0644 "$SRC/packaging/$PKG.desktop"                "$stage/usr/share/APPLaunch/applications/$PKG.desktop"
install -D -m 0644 "$SRC/assets/icon/${PKG}_100.png"            "$stage/usr/share/APPLaunch/share/images/$PKG.png"
install -D -m 0644 "$SRC/packaging/config.example.json"         "$stage/usr/share/$PKG/config.example.json"

doc=$stage/usr/share/doc/$PKG
sdk=$SRC/third_party/hermes-gadget-sdk
install -D -m 0644 "$sdk/LICENSE"                   "$doc/sdk/LICENSE"
install -D -m 0644 "$sdk/NOTICE"                    "$doc/sdk/NOTICE"
install -D -m 0644 "$sdk/THIRD_PARTY_NOTICES.md"    "$doc/sdk/THIRD_PARTY_NOTICES.md"
install -D -m 0644 "$sdk/LICENSES/QRCode-MIT.txt"   "$doc/sdk/LICENSES/QRCode-MIT.txt"
sed "s/@SDK_REVISION@/${CZ_SDK_REVISION:-unknown}/" "$SRC/packaging/debian/copyright" > "$doc/copyright"
# The 12x12 font for Chinese and Japanese is in the program (its wide build): the
# glyphs are under the font licenses, so they travel with it.
for f in Fusion-Pixel-OFL.txt Ark-Pixel-OFL.txt Cubic-11-License.txt Galmuri-OFL.txt; do
  install -D -m 0644 "$sdk/LICENSES/$f" "$doc/sdk/LICENSES/$f"
done
cat "$SRC/packaging/debian/copyright-cjk-font" >> "$doc/copyright"

echo "==> dpkg-shlibdeps (cross, arm64)"
# dpkg-shlibdeps wants a debian/control naming the binary package, and a
# DEBIAN directory in the staged tree to recognise it as the package root.
mkdir -p "$stage/DEBIAN"
printf 'Source: %s\n\nPackage: %s\nArchitecture: arm64\n' "$PKG" "$PKG" > "$work/debian/control"
shlibs=$(cd "$work" && CC=$TRIPLE-gcc dpkg-architecture -a arm64 -f -c \
  dpkg-shlibdeps -O -e"debian/$PKG/usr/bin/$PKG" 2>"$work/shlibdeps.stderr")
cat "$work/shlibdeps.stderr" >&2
depends=${shlibs#shlibs:Depends=}
[[ -n "$depends" && "$depends" != "$shlibs" ]] || { echo "dpkg-shlibdeps gave no Depends: $shlibs" >&2; exit 1; }
echo "    Depends: $depends"

echo "==> control"
installed_size=$(du -sk --apparent-size "$stage/usr" | cut -f1)
sed -e "s/@VERSION@/$version/" -e "s/@INSTALLED_SIZE@/$installed_size/" -e "s#@DEPENDS@#$depends#" \
  "$SRC/packaging/debian/control.in" > "$stage/DEBIAN/control"
(cd "$stage" && find usr -type f -print0 | sort -z | xargs -0 md5sum) \
  > "$stage/DEBIAN/md5sums"

# Modes the store and dpkg expect: directories and executables 0755, every
# other file 0644; owner root:root comes from --root-owner-group.
find "$stage" -type d -exec chmod 0755 {} +
find "$stage" -type f -exec chmod 0644 {} +
chmod 0755 "$bin"
if [[ "$mode" == app ]]; then
  chmod 0755 "$stage/usr/lib/$PKG/rocky-apt"
  chmod 0755 "$stage/usr/lib/$PKG/rocky-apt-check-host"
  test -f "$stage/usr/lib/systemd/system/rocky-apt-check.socket"
  test -f "$stage/usr/lib/systemd/system/rocky-apt-check@.service"
fi
# Reproducible archive: every mtime is the source date, not the build time.
if [[ -n "${SOURCE_DATE_EPOCH:-}" ]]; then
  find "$stage" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
fi

deb=$outdir/${PKG}_${version}_arm64.deb
mkdir -p "$outdir"
echo "==> dpkg-deb -> $deb"
dpkg-deb --root-owner-group -Zxz --build "$stage" "$deb"
dpkg-deb -I "$deb"
dpkg-deb -c "$deb"
ls -l "$deb"
sha256sum "$deb"
