#!/usr/bin/env bash
# Builds and self-checks the program in the same Ubuntu, with the same compiler, as the Check workflow on GitHub.
# Run it before every push. A newer compiler finds mistakes that an older one lets through, and each one that
# reaches GitHub sends out a "checks failed" email.
# It tests the files as they are now, committed or not. The first run downloads that Ubuntu and builds everything;
# later runs only build what changed.
# Needs Linux, root, and a processor with AVX2 (any from the last ten years). Usage: scripts/check-like-github.sh [arguments for --check]
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
# The workflow decides the version, so the two can't drift apart.
version="$(sed -n 's/^ *runs-on: ubuntu-\([0-9.]*\).*/\1/p' "$here/.github/workflows/check.yml" | head -1)"
[ -n "$version" ] || { echo "No 'runs-on: ubuntu-<version>' in check.yml" >&2; exit 1; }
[ "$(id -u)" = 0 ] || { echo "Run this as root (it uses chroot)." >&2; exit 1; }
root="${CHECK_ROOT:-/var/tmp/check-like-github}/ubuntu-$version"

if [ ! -e "$root/.ready" ]; then
  echo "Setting up Ubuntu $version in $root"
  rm -rf "${root:?}"
  mkdir -p "$root"
  site="https://cdimage.ubuntu.com/ubuntu-base/releases/$version/release"
  file="ubuntu-base-$version-base-amd64.tar.gz"
  curl -fsSL --retry 3 -o "$root.tar.gz" "$site/$file"
  sum="$(curl -fsSL --retry 3 "$site/SHA256SUMS" | awk -v f="*$file" '$2 == f { print $1 }')"
  echo "$sum  $root.tar.gz" | sha256sum --check --quiet
  tar -xzf "$root.tar.gz" -C "$root"
  rm "$root.tar.gz"
fi
cp -L /etc/resolv.conf "$root/etc/resolv.conf"
# Certificates from this machine, so that downloads also work behind a proxy with its own certificate.
mkdir -p "$root/etc/ssl/certs" "$root/src"
cp -L "${SSL_CERT_FILE:-/etc/ssl/certs/ca-certificates.crt}" "$root/etc/ssl/certs/host.crt"

# What runs inside that Ubuntu
cat > "$root/run.sh" <<'INSIDE'
set -euo pipefail
if [ ! -e /.ready ]; then
  # GitHub installs the amd64v3 packages. Their compiler makes code that rounds decimals differently (FMA instructions).
  echo 'APT::Architecture-Variants "amd64v3";' > /etc/apt/apt.conf.d/99variant
  # Some machines unpack absolute links as plain files. These four are needed by the upgrade, so dpkg makes them anew.
  for name in awk pager rmt which; do
    rm -f "/etc/alternatives/$name"
    update-alternatives --auto "$name"
  done
  apt-get -o Acquire::Retries=3 update -q
  apt-get -o Acquire::Retries=3 full-upgrade -yq
  apt-get -o Acquire::Retries=3 install -yq --no-install-recommends build-essential cmake git ca-certificates xz-utils \
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
  touch /.ready
fi
cd /src
g++ --version | head -1
mkdir -p build-github
cmake -S . -B build-github -DCMAKE_BUILD_TYPE=Release > build-github/configure.log || { cat build-github/configure.log; exit 1; }
cmake --build build-github -j"$(nproc)"
shopt -s nullglob
./build-github/ParametricCAD --check "$@" tests/models/*.pcad
INSIDE

# The mounts live in a namespace of their own, so they are gone when the script ends, also after an error.
export here root
exec unshare --mount --propagation private bash -euc '
  mount --bind "$here" "$root/src"
  mount --rbind /dev "$root/dev"
  mount -t proc proc "$root/proc"
  export SSL_CERT_FILE=/etc/ssl/certs/host.crt GIT_SSL_CAINFO=/etc/ssl/certs/host.crt CURL_CA_BUNDLE=/etc/ssl/certs/host.crt
  export HOME=/root TMPDIR=/tmp LC_ALL=C.UTF-8 DEBIAN_FRONTEND=noninteractive
  export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
  exec chroot "$root" bash /run.sh "$@"
' bash "$@"
