# Clean-room process

Periscope is MIT. The projects that found the C5 capture mechanism are GPL. We
may use the **facts** they published (register addresses, bit meanings, call
sequences, measured behaviour). We may not use their **expression**: code,
comments, prose, or the way their source is laid out.

## Two roles

| Role | May read GPL sources | Writes |
|---|---|---|
| **Spec author** ("dirty room") | Yes | Only `docs/c5-capture-mechanism.md`: facts in their own words, each one tagged with its source |
| **Implementer** ("clean room") | **No.** Not the repos, not their docs, not a search result quoting them | Everything else: firmware, tests, tools |

The implementer works from the spec, Espressif's public documentation and
headers, and our own bench measurements. When the spec is missing a fact, the
implementer **asks** and the spec author adds it. The implementer never goes
and looks.

## Rules for the spec

- Facts only: an address, a bit field, an order of operations, a number someone
  measured. No code blocks taken from a GPL source, and no paraphrase that keeps
  their structure line by line.
- Each fact gets a provenance tag: `[esp-sdr docs]`, `[ESPsoup docs]`,
  `[esp-sdr source]`, `[Espressif]`, or `[bench YYYY-MM-DD]`.
- Facts that depend on a closed Espressif PHY library are version-tagged. Our
  library build may differ from theirs, so each one is unverified until it has
  a `[bench]` tag.

## In practice with coding agents

- The session that wrote the first spec (2026-12-23) read esp-sdr and ESPsoup
  source. It is a spec author. It must not write Periscope firmware.
- Firmware sessions start fresh, read `AGENTS.md`, and are told not to fetch or
  open the projects listed in `NOTICE`.
- This is a good-faith process and a paper trail, not a legal opinion.
