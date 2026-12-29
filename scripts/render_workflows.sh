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
  count=$((count + 1))
  # The names of its external variables, in either quote style and with any
  # whitespace jsonnet allows around them.
  if ! vars=$(python3 -I -c '
import re, sys
text = open(sys.argv[1]).read()
found = re.findall(r"std\.extVar\(\s*([\x27\"])(.*?)\1\s*\)", text)
print("\n".join(sorted({name for _, name in found})))
' "$workflow"); then
    echo "FAIL: $name: could not read its external variables"
    failed=1
    continue
  fi
  args=()
  while read -r var; do
    [ -n "$var" ] && args+=(--ext-str "$var=1")
  done <<<"$vars"
  if ! rendered=$(jsonnet -J "$library" "${args[@]}" "$workflow"); then
    echo "FAIL: $name does not render"
    failed=1
    continue
  fi
  # Every block, at any depth, that names one of aegir's field or geometry
  # providers must sit directly in `resources`.
  if ! misplaced=$(python3 -I -c '
import json, re, sys
provider = re.compile(r"^(field|geometry)_[a-z_]+_provider$")
def walk(node, path):
    if isinstance(node, dict):
        cpp = node.get("cpp")
        if (isinstance(cpp, str) and provider.match(cpp)
                and not (len(path) == 2 and path[0] == "resources")):
            where = ".".join(path) or "the top level"
            print(f"{where} ({cpp})")
        for key, value in node.items():
            walk(value, path + [str(key)])
    elif isinstance(node, list):
        for index, value in enumerate(node):
            walk(value, path + [str(index)])
walk(json.load(sys.stdin), [])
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
