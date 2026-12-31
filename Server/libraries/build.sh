#!/bin/bash
#
# Builds the libraries for HomeControl as static libs in sysroot-<platform>.
# Called by ../bootstrap (which also puts cmake in the PATH).
#
#   build.sh fetch       only downloads the sources
#   build.sh arm|x64     builds

set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
root=$(cd "$here/.." && pwd)
platform=${1:-}
case $platform in
	arm|x64|fetch) ;;
	*) echo "Usage: $0 fetch|arm|x64" >&2; exit 1 ;;
esac

sysroot=$here/sysroot-$platform
sources=$here/buildlibs
toolchain_file=$root/build-$platform/toolchain-$platform.cmake
jobs=${JOBS:-$(nproc)}

source_of() { # <name> <git tag> <url>
	[ -f "$sources/$1/.complete-$2" ] && return
	rm -rf "${sources:?}/$1"
	git clone -q --depth 1 -b "$2" -c advice.detachedHead=false "$3" "$sources/$1"
	touch "$sources/$1/.complete-$2"
}

configure() { # <name> [cmake options...]
	local name=$1
	shift
	cmake -S "$sources/$name" -B "$sources/build-$name-$platform" -Wno-dev --no-warn-unused-cli \
		-DCMAKE_TOOLCHAIN_FILE="$toolchain_file" \
		-DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DCMAKE_INSTALL_PREFIX="$sysroot" \
		-DCMAKE_INSTALL_LIBDIR=lib \
		-DCMAKE_PREFIX_PATH="$sysroot" \
		-DBUILD_SHARED_LIBS=OFF \
		-DBUILD_TESTING=OFF \
		-DCMAKE_WARN_DEPRECATED=OFF \
		"$@"
}

build_cmake() { # <name> <git tag> [cmake options...]
	local name=$1 stamp=$sysroot/.$1-$2
	shift 2
	[ ! -f "$stamp" ] || return 0
	configure "$name" "$@"
	cmake --build "$sources/build-$name-$platform" -j "$jobs"
	cmake --install "$sources/build-$name-$platform"
	touch "$stamp"
}

build_openssl() { # <git tag>
	local stamp=$sysroot/.openssl-$1 build=$sources/build-openssl-$platform
	[ ! -f "$stamp" ] || return 0
	local config=(linux-x86_64)
	[ "$platform" != arm ] || config=(linux-armv4 "--cross-compile-prefix=$root/toolchain/arm-musl/bin/arm-linux-" -march=armv6)
	rm -rf "$build" && mkdir -p "$build"
	( cd "$build"
	  "$sources/openssl/Configure" "${config[@]}" --prefix="$sysroot" --libdir=lib --openssldir=/etc/ssl \
	      no-shared no-tests no-module no-engine
	  make -s -j "$jobs" build_libs
	  make -s install_dev )
	touch "$stamp"
}

# The database is MySQL 8. This C client also supports it, and is much easier to
# cross-compile than MySQL's own C++ connector.
build_mariadb() { # <git tag>
	local stamp=$sysroot/.mariadb-$1 build=$sources/build-mariadb-$platform
	[ ! -f "$stamp" ] || return 0
	# ARM code of its own has unused parameters
	configure mariadb -DCMAKE_C_FLAGS=-Wno-error=unused-parameter -DWITH_SSL=OPENSSL -DOPENSSL_ROOT_DIR="$sysroot" -DOPENSSL_USE_STATIC_LIBS=ON \
		-DWITH_EXTERNAL_ZLIB=OFF -DWITH_CURL=OFF -DWITH_UNIT_TESTS=OFF -DWITH_MYSQLCOMPAT=OFF \
		-DCLIENT_PLUGIN_CACHING_SHA2_PASSWORD=STATIC -DCLIENT_PLUGIN_SHA256_PASSWORD=STATIC \
		-DCLIENT_PLUGIN_DIALOG=OFF -DCLIENT_PLUGIN_AUTH_GSSAPI_CLIENT=OFF -DCLIENT_PLUGIN_ZSTD=OFF \
		-DCLIENT_PLUGIN_CLIENT_ED25519=OFF -DCLIENT_PLUGIN_MYSQL_CLEAR_PASSWORD=OFF -DCLIENT_PLUGIN_PARSEC=OFF
	cmake --build "$build" -j "$jobs" --target mariadbclient
	mkdir -p "$sysroot/lib" "$sysroot/include/mariadb"
	cp "$build/libmariadb/libmariadbclient.a" "$sysroot/lib/"
	cp -r "$sources/mariadb/include/." "$build/include/." "$sysroot/include/mariadb/"
	touch "$stamp"
}

GFLAGS=v2.2.2 GLOG=v0.4.0 GTEST=release-1.10.0 OPENSSL=openssl-3.0.22 MARIADB=v3.4.12

mkdir -p "$sources"
if [ "$platform" = fetch ]; then
	source_of gflags  $GFLAGS  https://github.com/gflags/gflags.git
	source_of glog    $GLOG    https://github.com/google/glog.git
	source_of gtest   $GTEST   https://github.com/google/googletest.git
	source_of openssl $OPENSSL https://github.com/openssl/openssl.git
	source_of mariadb $MARIADB https://github.com/mariadb-corporation/mariadb-connector-c.git
	exit 0
fi

mkdir -p "$sysroot/include"
ln -sfn "$root/toolchain/boost/boost" "$sysroot/include/boost"
build_cmake gflags $GFLAGS -DREGISTER_INSTALL_PREFIX=OFF -DREGISTER_BUILD_DIR=OFF
build_cmake glog   $GLOG
build_cmake gtest  $GTEST -DCMAKE_CXX_FLAGS=-Wno-error
build_openssl $OPENSSL
build_mariadb $MARIADB
echo "== Libraries for $platform are ready"
