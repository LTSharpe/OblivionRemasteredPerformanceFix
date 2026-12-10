# Optional artifact identity verification

Contributed by Necroseed, AI-assisted, under the project's MIT license (see the repository root LICENSE). Original source and test notices are retained.

This standalone utility reads a local ZIP and independently established SHA-256, byte-count and authority reference, verifies the ZIP manifest, and emits a JSON receipt to stdout. It uses temporary scratch storage for the snapshot and optional local Git-bundle verification; it does not extract to user-selected destinations, execute payloads, download code or start CI. It is not a hostile-input sandbox, proof of pin-provider authority, technical acceptance, antivirus check or installation approval. Use trusted artifacts and resource limits; receipts can contain local archive names, authority references and error text.

Requires Python standard library and optionally local Git for bundle verification. Run `python obv-artifact-intake.py --help` for the required pins and options. From this directory run `python -m unittest test_obv_artifact_intake` for the original synthetic suite. All 27 original synthetic tests passed on Linux in the handover check, including the optional Git cases. No new runtime or security guarantee is claimed.

The tool is optional and is not included in the benchmark kit, build, release or CI pipeline.
