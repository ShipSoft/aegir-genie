// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

// Full end-to-end chain on the production SHiP geometry: embedded GENIE
// (gsimple flux, production splines) -> Geant4 -> RNTuple output. This is
// the chain validated in docs/validation.md.
//
// Only the genie block is this repo's; the rest comes from aegir's workflow
// library (share/aegir/workflows/lib.libsonnet). phlex cannot be given an
// import path, so render with the jsonnet CLI first, with the input locations
// as external variables, e.g.
//   jsonnet -J "$CONDA_PREFIX/share/aegir/workflows" \
//       -V inputs=/path/to/inputs -V geometry=ship_geometry.db \
//       workflows/genie_ship_full.jsonnet > genie_ship_full.json
//   phlex -c genie_ship_full.json
// where `inputs` holds the (locally staged! never xrootd) shuffled gsimple
// flux, the spline XML, and the max-path-lengths cache, and `geometry` is a
// GeoModel db path (bare filenames resolve via
// $SHIPGEOMETRY_ROOT/share/geometry). Run from an aegir environment (Geant4
// data) with this repo's build/ on PHLEX_PLUGIN_PATH and GENIE pointing at
// this repo's env share/genie — see README.md.
local lib = import 'lib.libsonnet';
local S = std.extVar('inputs');
local geometry = std.extVar('geometry');
{
  stage: lib.stage,
  driver: lib.driver(200),
  // aegir's field and geometry, which phlex builds once, before any module
  // loads (resources since aegir 0.7).
  resources: {
    field: lib.null_field,
    geometry: lib.geomodel_geometry {
      db_file: geometry,  // the same db genie analyzes
      // Logical-volume names in ShipSoft/geometry. aegir knows no detector
      // id for these patterns, so each entry names its detector.
      sensitive_volumes: [
        { pattern: '/SHiP/decay_volume/sbt/sensors', detector: 'SurroundTagger' },
        { pattern: '/SHiP/timing_detector/bar', detector: 'TimingDetector' },
      ],
    },
  },
  sources: {
    genie: {
      cpp: 'genie_source',
      tune: 'G18_02a_02_11b',
      splines: S + '/gxspl-ship.xml',
      flux_file: S + '/gsimple_flux_shuffled.root',
      flux_format: 'gsimple',
      // The GeoModel world *is* the cave (no surrounding GDML super-world),
      // so no top_volume restriction is needed.
      geometry_file: geometry,
      seed: 20260709,
      // Computed and saved on the first run; flux-dependent (see README).
      // For gsimple flux the scan also advances the flux read position
      // (GSimpleNtpFlux does not rewind on Clear), so reuse one cache file
      // across runs for reproducible event sequences (the cache-building
      // run itself samples a different subsequence — use cache-loading runs
      // for comparisons).
      max_path_lengths_file: S + '/maxpl_ship.xml',
    },
  },
  modules: {
    geant4: lib.geant4 { concurrency: 1 },
    output: lib.full_output('genie_ship_full_output.root', 'genie_ship_full_validation.root'),
  },
}
