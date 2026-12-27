#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
#
# SPDX-License-Identifier: LGPL-3.0-or-later

# Render check: every workflow in workflows/ must evaluate with jsonnet against
# the workflow library of the installed aegir, and put aegir's field and
# geometry providers under `resources`, where aegir 0.7 registers them. CI
# runs none of the workflows, so a renamed lib.libsonnet function, or a block
# left where aegir no longer looks for it, would otherwise only show when
# somebody runs one. External variables get the placeholder value 1.
set -uo pipefail

workflows="$(cd "$(dirname "$0")/../workflows" && pwd)"
library="${CONDA_PREFIX:?run this in the pixi environment}/share/aegir/workflows"
failed=0
count=0

for workflow in "$workflows"/*.jsonnet; do
  name=$(basename "$workflow")
  args=()
  while read -r var; do
    args+=(--ext-str "$var=1")
  done < <(grep -o "std\.extVar('[^']*')" "$workflow" | sed "s/.*'\(.*\)'.*/\1/" | sort -u)
  count=$((count + 1))
  if ! rendered=$(jsonnet -J "$library" "${args[@]}" "$workflow"); then
    echo "FAIL: $name does not render"
    failed=1
    continue
  fi
  # Each block of a top-level table that names one of aegir's field or
  # geometry providers must be in `resources`.
  if ! misplaced=$(python3 -I -c '
import json, re, sys
config = json.load(sys.stdin)
provider = re.compile(r"^(field|geometry)_[a-z_]+_provider$")
for table, blocks in config.items():
    if table == "resources" or not isinstance(blocks, dict):
        continue
    for key, block in blocks.items():
        cpp = str(block.get("cpp", "")) if isinstance(block, dict) else ""
        if provider.match(cpp):
            print(f"{table}.{key} ({cpp})")
' <<<"$rendered"); then
    echo "FAIL: $name: could not check where its blocks are"
    failed=1
  elif [ -n "$misplaced" ]; then
    echo "FAIL: $name configures aegir resources outside \`resources\`: ${misplaced//$'\n'/, }"
    failed=1
  fi
done

[ "$count" -gt 0 ] || {
  echo "FAIL: no workflows found in $workflows"
  exit 1
}
[ "$failed" -eq 0 ] && echo "PASS: $count workflows render, with aegir's resources in place"
exit "$failed"
