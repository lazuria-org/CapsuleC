#!/bin/bash
# Check the tool with its own structural rules before exercising the judges against calibrated examples.
set -euo pipefail
cd "$CAPC_HOME"
./capc repo . --self
for compiler in clang gcc; do
  "$compiler" -std=gnu11 -Wall -Wextra -Werror -fsyntax-only src/capc.c
done
for suite in tests/*.sh; do
  [ "$suite" = tests/self.sh ] && continue
  echo "Running $suite"
  bash "$suite"
done
./capc fast capsules/face_masks
./capc calibrate capsules/face_masks
