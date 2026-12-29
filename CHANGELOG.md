# Changelog

All notable changes to this project will be documented in this file.

## [0.5.0] - 2026-12-29

### Features

- *(genie_source)* Draw and log a random seed when none is configured

### Bug fixes

- Keep linked libraries on macOS without --no-as-needed
- *(pixi)* Diff clang-tidy-diff against the merge base
- *(workflows)* Name the SBT and timing detector volumes in genie_ship_full
- Let clang-tidy and gcovr count the CPUs

### Refactor

- Register genie_source as an explicit provider
- Apply clang-tidy's mechanical fixes
- *(workflows)* Build the workflows from aegir's workflow library
- [**breaking**] Load aegir's field and geometry as phlex resources

### Documentation

- Link documentation site from README
- Give jsonnet aegir's workflow path for the full chain

### Styling

- *(scripts)* Satisfy ruff 0.17.7 in compare_genie_samples.py

### Testing

- Render every workflow against the installed aegir
- Find every external variable and misplaced provider

### Miscellaneous

- Build and test on linux-aarch64
- Open automated PRs as ship's mate
- Fail pull requests on new clang-tidy findings
- Update pixi lock file
- Sync shared configs
- Move pixi lock updates to Renovate
- Check the aggregator jobs with check-jobs

### Build

- Relock libjsonnet from conda-forge
- Require LLVM 20 for the clang-tidy-diff task
- Lock ROOT 6.42
- Relock shipgeometryservice with its Geant4 dependencies
- Keep co-developed SHiP packages out of the dev environment
- Move to geometry service 0.7
- Require aegir 0.7.1 and data-model 0.7, and relock
- Keep hdf5 on its serial build
## [0.4.0] - 2026-10-20

### Bug fixes

- *(pixi)* Cap shipdatamodel below 0.6

### Refactor

- [**breaking**] Move aegir-genie into SHiP::aegir::genie and onto data-model 0.6

### Build

- Resolve SHiP packages from ship-experiment/stable
- Keep ship-random below 0.3
- Move to ship-random 0.3
- Move to ship-random 0.4
- Move to geometry_service 0.6
## [0.3.0] - 2026-10-14

### Features

- [**breaking**] Require phlex 0.4.1

### Bug fixes

- Point activate.sh GENIE fallback at the default environment
- Clone the gsimple meta tree into the output file
- Guard the GENIE fallback against an unset CONDA_PREFIX
- Let a failed git diff fail the clang-tidy-diff task
- Publish the event header from genie_source

### Refactor

- Cache the inverse placement rotation
- Use aegir's installed generator-source helper
- Take PhiloxRng from ship-random

### Documentation

- Adopt AI policy
- Gsimple event sequence depends on the maxpl cache state
- The gsimple cache-building run is itself the shifted sequence
- Describe what the clang-tidy gate actually does, and fix the local check
- Drop the in-process chain limitation fixed by #13
- Drop notes that only record history

### Testing

- *(geom_analyzer)* Drop one analyzer before building the next

### Miscellaneous

- Grant config-sync job explicit permissions
- Gate merges on uniform aggregator checks
- Sync shared configs
- Check C++ against the Core Guidelines with clang-tidy
- Update pixi lock file
## [0.2.0] - 2026-07-25

### Features

- Share the geometry and its Geant4 thread with aegir's geant4_module
- Refuse spline files generated for a different tune

### Bug fixes

- Default to the packaged splines' tune G18_02a_02_11b

### Documentation

- Document the in-process genie+geant4 chain limitation

### Build

- Require the released shipgeometryservice >=0.3
- Refresh pixi.lock for shipgeometryservice 0.3.0
## [0.1.0] - 2026-07-16

### Features

- Vendor aegir's generator helper headers
- Add embedded GENIE source with SHiP flux driver
- Add gevgen_ship standalone generator app
- Support GENIE GSimple flux files
- Add statistical sample comparison script
- Add GSimple flux-file shuffle macro
- Analyze the GeoModel geometry directly, replacing the GDML path

### Bug fixes

- Make plugin and gevgen_ship event sequences identical
- Scan max path lengths with the flux, not the box scanner
- Weight the delivered-POT accounting by ray weights
- Validate top_volume against the imported geometry
- Fail loudly on flux PDG codes unknown to GENIE
- Derive per-event RNG streams injectively from (seed, event)
- Harden geometry resolution and analyzer cleanup paths

### Refactor

- Extract shared GENIE driver assembly
- Small cleanups and C++23 modernizations
- Unify the ordered-generation paths in genie_source

### Documentation

- Validate against gevgen_fnal and the full phlex chain
- Record geometry-analyzer validation results

### Styling

- Clang-format

### Testing

- Report unexpected exceptions instead of aborting

### Miscellaneous

- Scaffold GPL-3.0 plugin repository
- Relicense sources to LGPL-3.0-or-later

### Build

- Collapse to a single pixi environment
- Consume genie from prefix.dev/ship
- Add lint, CI, Doxygen and release tooling
- Compile shared sources once via an OBJECT library
- Depend on the genie-splines-ship package
- Require the released shipgeometryservice >=0.2
