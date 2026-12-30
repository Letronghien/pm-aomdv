#!/usr/bin/env bash
# Hash of the complete simulation source code
cd "$(dirname "$0")/../src" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum | sha256sum | cut -c1-16
