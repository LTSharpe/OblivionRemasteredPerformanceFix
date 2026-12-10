# Optional control-noise sensitivity diagnostic

Contributed by Necroseed, AI-assisted, under the project's MIT license (see the repository root LICENSE). Original source and test notices are retained.

This standalone Python module reads caller-supplied positive paired A/B/A2 observations and provenance in memory, and returns a dictionary of control-noise measures, conditional median intervals and a retained or downgraded screen. It does not read or write files, collect data, start a game, or modify the primary benchmark estimator. It is not a calibrated FPS predictor or a mandatory acceptance gate. Independence must be established separately.

Requires Python and NumPy (not bundled). From this directory, the original synthetic tests can be run with `python -m unittest v142.test_control`. Import `check` from `v142.conservative_screen` for optional use. The original nine synthetic tests passed on Linux with NumPy 2.3.5 in the handover check. No current gameplay A/B or Windows runtime qualification is claimed.

The tool is optional and is not included in the benchmark kit, build, release or CI pipeline.
