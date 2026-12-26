#!/bin/bash
set -eu
exec bash "$CAPC_HOME/jvm/adapter" "$(dirname "$0")/.." direct "$1" "$2"
