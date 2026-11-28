// SPDX-FileCopyrightText: 2026 CERN for the benefit of the SHiP Collaboration
//
// SPDX-License-Identifier: LGPL-3.0-or-later

#include "genie_driver_setup.hpp"

#include <TChain.h>
#include <TPythia6.h>
#include <TRandom3.h>

#include <SHiP/random/philox_rng.hpp>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string_view>
#include <thread>

#include "Framework/EventGen/EventRecord.h"
#include "Framework/EventGen/GMCJDriver.h"
#include "Framework/GHEP/GHepParticle.h"
#include "Framework/Numerical/RandomGen.h"
#include "Framework/Utils/AppInit.h"
#include "Framework/Utils/RunOpt.h"
#include "SHiP/GeometryService/Geant4Geometry.h"
#include "SHiP/GeometryService/GeometryService.h"
#include "Tools/Flux/GFluxExposureI.h"
#include "Tools/Flux/GSimpleNtpFlux.h"
#include "flux_driver.hpp"
#include "geom_analyzer.hpp"

namespace SHiP::aegir::genie {

namespace {

// Philox stream selector for the GENIE reseeding, distinct from the other
// aegir generators (see SHiP::random::PhiloxRng).
constexpr std::uint32_t kGenieStream = 0x47454E49;  // "GENI"

// Startup sanity log: the first flux ray (SI meters, per the GFluxI
// contract) next to the scan volume's bounding box in the same frame and
// units, so coordinate-frame or unit mismatches between flux file and
// geometry are visible immediately.
void log_frame_check(GenieSourceConfig const& cfg, GeomAnalyzer const& geom,
                     ::genie::GFluxI& flux) {
  double x = 0;
  double y = 0;
  double z = 0;
  double e = 0;
  int pdg = 0;
  if (auto* ship = dynamic_cast<FluxDriver*>(&flux)) {
    auto const first = ship->peek_first_ray();
    x = first.position.X();
    y = first.position.Y();
    z = first.position.Z();
    e = first.momentum.E();
    pdg = first.pdg;
  } else if (auto* gs = dynamic_cast<::genie::flux::GSimpleNtpFlux*>(&flux)) {
    // Reading the chain fills the driver's current-entry buffer; harmless,
    // because the driver re-reads whatever entry it needs on GenerateNext.
    gs->GetFluxTChain()->GetEntry(0);
    auto const* entry = gs->GetCurrentEntry();
    x = entry->vtxx;
    y = entry->vtxy;
    z = entry->vtxz;
    e = entry->E;
    pdg = entry->pdg;
  }
  auto const& box = geom.extents();
  std::fprintf(
      stderr,
      "[genie-driver] frame check: first flux ray (%s) pdg=%d E=%g GeV at "
      "(%g, %g, %g) m; scan volume '%s' spans x [%g, %g] y [%g, %g] "
      "z [%g, %g] m\n",
      cfg.flux_format.c_str(), pdg, e, x, y, z,
      cfg.top_volume.empty() ? "<world>" : cfg.top_volume.c_str(), box.lo.X(),
      box.hi.X(), box.lo.Y(), box.hi.Y(), box.lo.Z(), box.hi.Z());
}

}  // namespace

GenieDriverBundle::GenieDriverBundle() = default;
GenieDriverBundle::GenieDriverBundle(GenieDriverBundle&&) noexcept = default;
GenieDriverBundle& GenieDriverBundle::operator=(GenieDriverBundle&&) noexcept =
    default;
GenieDriverBundle::~GenieDriverBundle() = default;

::genie::flux::GFluxExposureI* GenieDriverBundle::exposure() const {
  return dynamic_cast<::genie::flux::GFluxExposureI*>(flux.get());
}

std::string spline_file_tune(std::string const& path) {
  std::ifstream in{path, std::ios::binary};
  if (!in) {
    return {};
  }

  // gzip-compressed spline files (magic 1f 8b) are not sniffed.
  char magic[2] = {};
  in.read(magic, 2);
  if (in.gcount() == 2 && magic[0] == '\x1f' && magic[1] == '\x8b') {
    return {};
  }
  in.seekg(0);

  // The header sits within the first handful of lines; scan a bounded
  // window so a multi-hundred-MB spline file is never read whole.
  constexpr int kHeaderLines = 100;
  constexpr std::string_view kTag = "<genie_tune name=\"";
  std::string line;
  for (int i = 0; i < kHeaderLines && std::getline(in, line); ++i) {
    auto const pos = line.find(kTag);
    if (pos == std::string::npos) {
      continue;
    }
    auto const start = pos + kTag.size();
    auto const end = line.find('"', start);
    if (end == std::string::npos) {
      return {};
    }
    return line.substr(start, end - start);
  }
  return {};
}

GenieDriverBundle make_genie_driver(GenieSourceConfig const& cfg,
                                    std::string const& context,
                                    GeomAnalyzer::G4Teardown teardown) {
  cfg.validate(context);

  // 1. Tune selection — before any access to PDGLibrary or AlgFactory.
  auto* run_opt = ::genie::RunOpt::Instance();
  run_opt->SetTuneName(cfg.tune);
  if (!run_opt->Tune()) {
    throw std::runtime_error(context + ": tune '" + cfg.tune +
                             "' not recognised by GENIE");
  }
  run_opt->BuildTune();

  // 2. Tame GENIE's logging (ships with the GENIE config files; resolved
  //    via $GENIE/config).
  ::genie::utils::app_init::MesgThresholds("Messenger_whisper.xml");

  // 3. Base RNG seed; callers re-seed per event via reseed_event().
  ::genie::utils::app_init::RandGen(cfg.seed);

  // 4. Cross-section splines. XSecTable exit()s the process when the file
  //    is unusable, so cfg.validate() checked its existence up front. A
  //    tune mismatch, however, is silent: GENIE finds no usable splines for
  //    the tune's algorithms and recomputes every cross section numerically
  //    — hours to days at 100% CPU before the first event. Refuse it here.
  if (auto const file_tune = spline_file_tune(cfg.spline_file);
      !file_tune.empty() && file_tune != cfg.tune) {
    throw std::runtime_error(
        context + ": spline file '" + cfg.spline_file +
        "' was generated for tune '" + file_tune +
        "' but the configured tune is '" + cfg.tune +
        "' — GENIE would silently recompute all cross sections numerically "
        "(days of CPU). Use matching splines, or set tune '" +
        file_tune +
        "' (the packaged genie-splines-ship is G18_02a_02_11b only)");
  }
  ::genie::utils::app_init::XSecTable(cfg.spline_file, true);

  GenieDriverBundle bundle;

  // 5. Geometry: the same GeoModel db the Geant4 side tracks through,
  //    converted to Geant4 and analyzed directly (GeomAnalyzer works in
  //    SI, no unit configuration needed). sharedFromFile and
  //    Geant4Geometry::of hand aegir's geometry provider the same instances
  //    in the full in-process chain, so the geometry is loaded and converted
  //    exactly once.
  bundle.geom = std::make_unique<GeomAnalyzer>(
      SHiP::Geant4Geometry::of(SHiP::GeometryService::sharedFromFile(
          resolve_geometry_file(cfg.geometry_file, context))),
      cfg.top_volume, teardown);

  // 6. Flux. Both drivers cycle through the file indefinitely so
  //    KeepOnThrowingFluxNeutrinos always finds a ray; delivered POT is
  //    accounted through GFluxExposureI either way.
  if (cfg.flux_format == "gsimple") {
    // GENIE's own GSimple flux driver — the format the SHiP neutrino group
    // produces for gevgen_fnal. Entry positions are lab-frame meters (SI,
    // matching the GFluxI contract), momenta GeV; we assume the SHiP global
    // frame, i.e. the same frame as the GDML geometry.
    //
    // Weighted rays: by default the driver unweights internally
    // (GenerateNext accept–rejects on wgt/maxWgt, drawing from
    // RandomGen::RndFlux — covered by reseed_event — and then reports
    // Weight() = 1), exactly as in gevgen_fnal, which never calls
    // SetGenWeighted. Combined with GMCJDriver::ForceSingleProbScale the
    // generated events are unweighted.
    auto gsimple = std::make_unique<::genie::flux::GSimpleNtpFlux>();
    // The second argument is a config string for this driver (not a beam
    // location): "no-offset-index" starts at entry 0 instead of a
    // RandomGen-chosen random offset, keeping runs trivially reproducible
    // and file consumption aligned between the plugin and gevgen_ship.
    gsimple->LoadBeamSimData(cfg.flux_file, "no-offset-index");
    if (gsimple->End()) {
      throw std::runtime_error(context +
                               ": GSimpleNtpFlux loaded no flux "
                               "entries from '" +
                               cfg.flux_file + "'");
    }
    gsimple->SetNumOfCycles(0);  // 0 = recycle indefinitely (as gevgen_fnal)
    bundle.flux = std::move(gsimple);
  } else {
    bundle.flux = std::make_unique<FluxDriver>(cfg.flux_file,
                                               /*cycle=*/true);
  }

  log_frame_check(cfg, *bundle.geom, *bundle.flux);

  // Max-path-length scan strategy: scan with the actual flux, as gevgen_fnal
  // does by default. The alternative box scanner throws random-direction
  // rays from the bounding-box faces and never samples beam-like axial paths
  // through long, thin volumes, so it underestimates the maximum
  // density-weighted path lengths for a forward beam — GMCJDriver's
  // probability normalisation then fails mid-run ("negative no-interaction
  // probability", followed by exit(1)). The scan consumes flux rays (10000
  // by default) before event generation; ComputeMaxPathLengths resets the
  // exposure history afterwards via Clear("CycleHistory"), so the scan does
  // not count towards the delivered POT. Consequently a cached
  // max_path_lengths_file depends on the flux as well as the geometry —
  // regenerate it when either changes.
  //
  // Flux read position after the scan: FluxDriver::Clear also rewinds to
  // entry 0, so for flux_format 'ship' event generation consumes the same
  // ray sequence whether the scan ran or a cached file was loaded. GENIE's
  // GSimpleNtpFlux::Clear only resets the exposure counters and does NOT
  // rewind, so for 'gsimple' the first run (scan consumes ~scanner_particles_
  // rays) generates from a different flux subsequence than later runs that
  // load the cache (exactly as gevgen_fnal behaves). For exact 'gsimple'
  // reproduction, generate the cache once and reuse it for every run: the
  // cache-building run's own events come from the shifted subsequence, so
  // only runs that load the pre-existing cache reproduce each other — don't
  // compare the cache-building run's output against theirs.
  bundle.geom->SetScannerFlux(bundle.flux.get());

  // 7. MC job driver.
  bundle.driver = std::make_unique<::genie::GMCJDriver>();
  bundle.driver->UseFluxDriver(bundle.flux.get());
  bundle.driver->UseGeomAnalyzer(bundle.geom.get());
  bundle.driver->UseSplines();
  bundle.driver->ForceSingleProbScale();             // unweighted events
  bundle.driver->KeepOnThrowingFluxNeutrinos(true);  // one interaction/event

  // The max-path-lengths geometry scan is expensive; cache it as XML when
  // the config names a file.
  bool const use_cached = !cfg.max_path_lengths_file.empty() &&
                          std::filesystem::exists(cfg.max_path_lengths_file);
  if (use_cached &&
      !bundle.driver->UseMaxPathLengths(cfg.max_path_lengths_file)) {
    throw std::runtime_error(
        context + ": failed to load max path lengths from '" +
        cfg.max_path_lengths_file + "' — delete the file to recompute it");
  }

  bundle.driver->Configure();

  if (!cfg.max_path_lengths_file.empty() && !use_cached) {
    bundle.geom->GetMaxPathLengths().SaveAsXml(cfg.max_path_lengths_file);
  }

  return bundle;
}

void reseed_event(long base_seed, std::uint32_t event_number) {
  // The event number selects a Philox counter sub-stream; the key stays
  // (base seed, stream), so distinct (seed, event) pairs draw from disjoint
  // counter ranges. The derived TRandom3 seed is one 32-bit value, so
  // accidental birthday collisions (~N²/2³³ over N events) are possible.
  // cfg.validate() guarantees base_seed fits in 32 bits.
  SHiP::random::PhiloxRng rng{static_cast<std::uint32_t>(base_seed),
                              kGenieStream, event_number};
  // TRandom3 seeds are UInt_t; keep the full 32-bit range but avoid 0
  // (which TRandom3 interprets as "seed from clock").
  auto const seed = 1 + static_cast<long>(rng.uniform() * 4294967294.0);
  // Reseeds GENIE's TRandom3 *and* ROOT's global gRandom (a plain global,
  // not thread-local — verified for the conda ROOT build).
  ::genie::RandomGen::Instance()->SetSeed(seed);
  // Pythia6's hadronization draws come from its own Fortran RANMAR generator
  // (pyr_ in libPythia6, MRPY common block) — a hidden RNG stream that
  // RandomGen::SetSeed does not touch and whose state otherwise carries
  // across events. Reseed it too (MRPY(1) must be < 900000000; MRPY(2) = 0
  // forces re-initialization on the next PYR call), so a GENIE event is a
  // pure function of (base seed, event number, flux position).
  auto* py6 = TPythia6::Instance();
  py6->SetMRPY(1, 1 + static_cast<int>(rng.uniform() * 899999998.0));
  py6->SetMRPY(2, 0);
  if (std::getenv("AEGIR_GENIE_RNG_TRACE")) {
    std::fprintf(stderr,
                 "[rng-trace] reseed event=%u base_seed=%ld seed=%ld "
                 "thread=%zu gRandom=%p gRandom_first=%.17g\n",
                 event_number, base_seed, seed,
                 std::hash<std::thread::id>{}(std::this_thread::get_id()),
                 static_cast<void*>(gRandom), [] {
                   TRandom3 probe;
                   probe.SetSeed(gRandom->GetSeed());
                   return probe.Rndm();
                 }());
  }
}

void trace_event(std::uint32_t event_number, ::genie::EventRecord const& event,
                 ::genie::GFluxI& flux) {
  if (!std::getenv("AEGIR_GENIE_RNG_TRACE")) {
    return;
  }
  auto const* vtx = event.Vertex();
  auto const* exposure = dynamic_cast<::genie::flux::GFluxExposureI*>(&flux);
  std::fprintf(stderr,
               "[rng-trace] event=%u flux_index=%ld rays_used=%ld "
               "vtx=(%.17g, %.17g, %.17g) n_entries=%d probe_pdg=%d\n",
               event_number, flux.Index(),
               exposure ? exposure->NFluxNeutrinos() : -1, vtx->X(), vtx->Y(),
               vtx->Z(), event.GetEntries(),
               event.Particle(0) ? event.Particle(0)->Pdg() : 0);
}

}  // namespace SHiP::aegir::genie
